module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>
#include <QColor>
#include <QDateTime>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QMatrix4x4>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>
#include <QVector2D>
#include <QVector3D>

module Artifact.Layer.Procedural3D;

import Artifact.Render.IRenderer;
import Artifact.Composition.Abstract;
import Artifact.Layer.Shape;
import Artifact.Mask.LayerMask;
import Artifact.Mask.Path;
import Audio.Segment;
import Color.Float;
import Material.Material;
import Mesh;
import Geometry.MeshDeform;
import Image.ImageF32x4_RGBA;
import Procedural3DGenerators;
import Size;
import Frame.Position;
import Time.Rational;
import Utils.String.UniString;
import Utils.Id;
import Memory.SharedPtr;

namespace Artifact {

namespace {

constexpr int kSettingsVersion = 1;

QJsonObject colorToJson(const QColor& color)
{
    return {
        {QStringLiteral("r"), color.red()},
        {QStringLiteral("g"), color.green()},
        {QStringLiteral("b"), color.blue()},
        {QStringLiteral("a"), color.alpha()}
    };
}

QColor colorFromJson(const QJsonValue& value, const QColor& fallback)
{
    if (!value.isObject()) {
        return fallback;
    }
    const auto object = value.toObject();
    return QColor(
        std::clamp(object.value(QStringLiteral("r")).toInt(fallback.red()), 0, 255),
        std::clamp(object.value(QStringLiteral("g")).toInt(fallback.green()), 0, 255),
        std::clamp(object.value(QStringLiteral("b")).toInt(fallback.blue()), 0, 255),
        std::clamp(object.value(QStringLiteral("a")).toInt(fallback.alpha()), 0, 255));
}

ArtifactCore::Mesh makeMesh(const ArtifactCore::Procedural3DMeshData& generated)
{
    ArtifactCore::Mesh mesh;
    if (generated.vertices.empty() || generated.indices.size() < 3u) {
        return mesh;
    }

    mesh.setVertexCount(static_cast<int>(generated.vertices.size()));
    auto positions = mesh.vertexAttributes().add<QVector3D>("position");
    auto normals = mesh.vertexAttributes().add<QVector3D>("normal");
    auto uvs = mesh.vertexAttributes().add<QVector2D>("uv");
    for (int index = 0; index < static_cast<int>(generated.vertices.size()); ++index) {
        const auto& vertex = generated.vertices[static_cast<std::size_t>(index)];
        (*positions)[index] = QVector3D(vertex.px, vertex.py, vertex.pz);
        (*normals)[index] = QVector3D(vertex.nx, vertex.ny, vertex.nz);
        (*uvs)[index] = QVector2D(vertex.u, vertex.v);
    }

    for (std::size_t index = 0; index + 2u < generated.indices.size(); index += 3u) {
        mesh.addPolygon({
            static_cast<int>(generated.indices[index]),
            static_cast<int>(generated.indices[index + 1u]),
            static_cast<int>(generated.indices[index + 2u])
        });
    }
    mesh.updateBounds();
    return mesh;
}

bool drawCloth3DWireOverlay(ArtifactProcedural3DLayer* layer,
                              ArtifactIRenderer* renderer,
                              const QMatrix4x4& model,
                              float opacity,
                              float thickness)
{
    if (!layer || !renderer || !layer->hasCloth3DPhysics()) {
        return false;
    }
    const auto cloth = layer->cloth3DDeformationMesh();
    if (!cloth.isValid() || cloth.positions.size() < 9) {
        return false;
    }
    const std::size_t vertexCount = cloth.positions.size() / 3;
    const ArtifactCore::FloatColor color{1.0f, 1.0f, 1.0f, opacity};
    // 三角形辺をなぞるだけ。PSO/マテリアル変更なしの最小可視化。
    for (std::size_t i = 0; i + 2 < cloth.indices.size(); i += 3) {
        const std::uint32_t ia = cloth.indices[i];
        const std::uint32_t ib = cloth.indices[i + 1];
        const std::uint32_t ic = cloth.indices[i + 2];
        if (ia >= vertexCount || ib >= vertexCount || ic >= vertexCount) {
            continue;
        }
        const QVector3D pa(cloth.positions[ia * 3],
                           cloth.positions[ia * 3 + 1],
                           cloth.positions[ia * 3 + 2]);
        const QVector3D pb(cloth.positions[ib * 3],
                           cloth.positions[ib * 3 + 1],
                           cloth.positions[ib * 3 + 2]);
        const QVector3D pc(cloth.positions[ic * 3],
                           cloth.positions[ic * 3 + 1],
                           cloth.positions[ic * 3 + 2]);
        const QVector3D ma = model.map(pa);
        const QVector3D mb = model.map(pb);
        const QVector3D mc = model.map(pc);
        renderer->draw3DLine({ma.x(), ma.y(), ma.z()},
                             {mb.x(), mb.y(), mb.z()}, color, thickness);
        renderer->draw3DLine({mb.x(), mb.y(), mb.z()},
                             {mc.x(), mc.y(), mc.z()}, color, thickness);
        renderer->draw3DLine({mc.x(), mc.y(), mc.z()},
                             {ma.x(), ma.y(), ma.z()}, color, thickness);
    }
    return true;
}

QPointF cubicPoint(const QPointF& p0,
                   const QPointF& p1,
                   const QPointF& p2,
                   const QPointF& p3,
                   float t)
{
    const float oneMinusT = 1.0f - t;
    const float a = oneMinusT * oneMinusT * oneMinusT;
    const float b = 3.0f * oneMinusT * oneMinusT * t;
    const float c = 3.0f * oneMinusT * t * t;
    const float d = t * t * t;
    return QPointF(
        p0.x() * a + p1.x() * b + p2.x() * c + p3.x() * d,
        p0.y() * a + p1.y() * b + p2.y() * c + p3.y() * d);
}

} // namespace

class ArtifactProcedural3DLayer::Impl {
public:
    // Deform slot: 0=None, 1=Bend, 2=Twist, 3=Taper, 4=Displace, 5=Wave,
    // 6=Bulge, 7=Spherify, 8=Shear, 9=Pucker, 10=Stretch, 11=Noise, 12=Smooth.
    // Flat fields; each deformer reads its documented subset.
    struct DeformSettings {
        int type = 0;
        float centerX = 0.0f;
        float centerY = 0.0f;
        float centerZ = 0.0f;
        int axisA = 1;
        int axisB = 0;
        float amount = 0.0f;
        float angle = 0.0f;
        float frequency = 0.25f;
        int octaves = 3;
        int seed = 42;
        float radius = 0.0f;
        float dirX = 0.0f;
        float dirY = 1.0f;
        float dirZ = 0.0f;
        float strength = 0.5f;
        int iterations = 1;
        float speed = 1.0f;
        int subdivLevels = 0;
    };
    Procedural3DLayerKind kind = Procedural3DLayerKind::Terrain;
    ArtifactCore::TerrainSettings terrain;
    ArtifactCore::PathTubeSettings pathTube;
    ArtifactCore::TextExtrudeSettings textExtrude;
    ArtifactCore::TextExtrudeDiagnostics textExtrudeDiagnostics;
    QStringList textFontFingerprints;
    QStringList expectedTextFontFingerprints;
    bool compareTextFontFingerprints = false;
    bool textFontIdentityChanged = false;
    bool textFontIdentityUnverified = false;
    DeformSettings deform;
    ArtifactCore::Procedural3DShading shading = ArtifactCore::Procedural3DShading::Solid;
    QColor baseColor = QColor(86, 205, 179);
    float wireThickness = 1.0f;
    QString terrainHeightSourcePath;
    QString terrainTextureSourcePath;
    QString loadedTerrainTextureSourcePath;
    float terrainAudioGain = 4.0f;
    QString pathSourceLayerId;
    ArtifactCore::ImageF32x4_RGBA terrainHeightImage;
    QString loadedTerrainHeightSourcePath;
    qint64 loadedTerrainHeightModifiedMs = -1;
    ArtifactCore::Material material = ArtifactCore::Material::makeDefault();
    ArtifactCore::Mesh mesh;
    qint64 cachedFrame = -1;
    int cachedQuality = -1;
    std::uint64_t revision = 1u;
    std::uint64_t cachedRevision = 0u;

    void invalidate()
    {
        ++revision;
        cachedFrame = -1;
        cachedQuality = -1;
    }

    void refreshTerrainHeightSource()
    {
        if (kind != Procedural3DLayerKind::Terrain ||
            terrain.heightSource != ArtifactCore::TerrainHeightSource::ImageLuminance ||
            terrainHeightSourcePath.isEmpty()) {
            if (!terrain.heightSamples.empty()) {
                terrain.heightSamples.clear();
                terrain.heightSampleWidth = 0;
                terrain.heightSampleHeight = 0;
                ++revision;
            }
            return;
        }

        const QFileInfo sourceInfo(terrainHeightSourcePath);
        const qint64 modifiedMs = sourceInfo.exists()
            ? sourceInfo.lastModified().toMSecsSinceEpoch()
            : -1;
        if (loadedTerrainHeightSourcePath == terrainHeightSourcePath &&
            loadedTerrainHeightModifiedMs == modifiedMs) {
            return;
        }

        loadedTerrainHeightSourcePath = terrainHeightSourcePath;
        loadedTerrainHeightModifiedMs = modifiedMs;
        terrain.heightSamples.clear();
        terrain.heightSampleWidth = 0;
        terrain.heightSampleHeight = 0;
        if (terrainHeightImage.load(terrainHeightSourcePath) &&
            !terrainHeightImage.isEmpty()) {
            const int width = std::clamp(terrainHeightImage.width(), 1, 1024);
            const int height = std::clamp(terrainHeightImage.height(), 1, 1024);
            terrain.heightSampleWidth = width;
            terrain.heightSampleHeight = height;
            terrain.heightSamples.resize(
                static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
            for (int y = 0; y < height; ++y) {
                const int sourceY = height <= 1
                    ? 0
                    : static_cast<int>(std::lround(
                          static_cast<double>(y) *
                          static_cast<double>(terrainHeightImage.height() - 1) /
                          static_cast<double>(height - 1)));
                for (int x = 0; x < width; ++x) {
                    const int sourceX = width <= 1
                        ? 0
                        : static_cast<int>(std::lround(
                              static_cast<double>(x) *
                              static_cast<double>(terrainHeightImage.width() - 1) /
                              static_cast<double>(width - 1)));
                    const auto pixel = terrainHeightImage.getPixel(sourceX, sourceY);
                    terrain.heightSamples[
                        static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                        static_cast<std::size_t>(x)] =
                        std::clamp(
                            pixel.r() * 0.2126f +
                            pixel.g() * 0.7152f +
                            pixel.b() * 0.0722f,
                            0.0f,
                            1.0f);
                }
            }
        }
        ++revision;
    }

    void refreshPathSource(ArtifactAbstractComposition* composition, qint64 frame)
    {
        if (kind != Procedural3DLayerKind::PathTube ||
            pathTube.pathSource != ArtifactCore::ProceduralPathSource::ControlPoints ||
            !composition ||
            pathSourceLayerId.isEmpty()) {
            return;
        }

        const auto source = composition->layerById(ArtifactCore::LayerID(pathSourceLayerId));
        if (!source) {
            if (!pathTube.pathPoints.empty()) {
                pathTube.pathPoints.clear();
                ++revision;
            }
            return;
        }

        std::vector<QPointF> sampled;
        bool closed = false;
        if (source->maskCount() > 0) {
            const LayerMask layerMask = source->mask(0);
            if (layerMask.isEnabled() && layerMask.maskPathCount() > 0) {
                const MaskPath path = layerMask.maskPath(0).sampleAtFrame(frame);
                const int count = path.vertexCount();
                closed = path.isClosed();
                if (count > 0) {
                    sampled.push_back(path.vertex(0).position);
                    const int segmentCount = closed ? count : count - 1;
                    for (int segment = 0; segment < segmentCount; ++segment) {
                        const MaskVertex a = path.vertex(segment);
                        const MaskVertex b = path.vertex((segment + 1) % count);
                        const QPointF controlA = a.position + a.outTangent;
                        const QPointF controlB = b.position + b.inTangent;
                        for (int step = 1; step <= 8; ++step) {
                            sampled.push_back(cubicPoint(
                                a.position,
                                controlA,
                                controlB,
                                b.position,
                                static_cast<float>(step) / 8.0f));
                        }
                    }
                    if (closed && sampled.size() > 1u) {
                        sampled.pop_back();
                    }
                }
            }
        }

        if (sampled.size() < 2u) {
            if (const auto* shape = dynamic_cast<ArtifactShapeLayer*>(source.get())) {
                if (shape->hasCustomPath()) {
                    const auto vertices = shape->customPathVertices();
                    closed = shape->customPathClosed();
                    if (!vertices.empty()) {
                        sampled.push_back(vertices.front().pos);
                        const int count = static_cast<int>(vertices.size());
                        const int segmentCount = closed ? count : count - 1;
                        for (int segment = 0; segment < segmentCount; ++segment) {
                            const auto& a = vertices[static_cast<std::size_t>(segment)];
                            const auto& b = vertices[
                                static_cast<std::size_t>((segment + 1) % count)];
                            for (int step = 1; step <= 8; ++step) {
                                sampled.push_back(cubicPoint(
                                    a.pos,
                                    a.pos + a.outTangent,
                                    b.pos + b.inTangent,
                                    b.pos,
                                    static_cast<float>(step) / 8.0f));
                            }
                        }
                        if (closed && sampled.size() > 1u) {
                            sampled.pop_back();
                        }
                    }
                } else if (shape->hasCustomPolygon()) {
                    sampled = shape->customPolygonPoints();
                    closed = shape->customPolygonClosed();
                } else {
                    const float halfWidth = std::max(0.5f, shape->shapeWidth() * 0.5f);
                    const float halfHeight = std::max(0.5f, shape->shapeHeight() * 0.5f);
                    if (shape->shapeType() == ShapeType::Ellipse) {
                        constexpr int kEllipseSamples = 32;
                        for (int sample = 0; sample < kEllipseSamples; ++sample) {
                            const float angle =
                                static_cast<float>(sample) /
                                static_cast<float>(kEllipseSamples) *
                                6.28318530718f;
                            sampled.emplace_back(
                                std::cos(angle) * halfWidth,
                                std::sin(angle) * halfHeight);
                        }
                        closed = true;
                    } else if (shape->shapeType() == ShapeType::Line) {
                        sampled = {
                            QPointF(-halfWidth, 0.0),
                            QPointF(halfWidth, 0.0)
                        };
                        closed = false;
                    } else {
                        sampled = {
                            QPointF(-halfWidth, -halfHeight),
                            QPointF(halfWidth, -halfHeight),
                            QPointF(halfWidth, halfHeight),
                            QPointF(-halfWidth, halfHeight)
                        };
                        closed = true;
                    }
                }
            }
        }

        std::vector<std::array<float, 3>> normalizedPoints;
        if (sampled.size() >= 2u) {
            double minX = sampled.front().x();
            double maxX = minX;
            double minY = sampled.front().y();
            double maxY = minY;
            for (const auto& point : sampled) {
                minX = std::min(minX, point.x());
                maxX = std::max(maxX, point.x());
                minY = std::min(minY, point.y());
                maxY = std::max(maxY, point.y());
            }
            const double centerX = (minX + maxX) * 0.5;
            const double centerY = (minY + maxY) * 0.5;
            const double extent = std::max(1.0e-6, std::max(maxX - minX, maxY - minY));
            normalizedPoints.reserve(sampled.size());
            for (const auto& point : sampled) {
                normalizedPoints.push_back({
                    static_cast<float>((point.x() - centerX) * 2.0 / extent),
                    static_cast<float>((point.y() - centerY) * 2.0 / extent),
                    0.0f
                });
            }
        }

        if (pathTube.pathPoints != normalizedPoints ||
            pathTube.pathClosed != closed) {
            pathTube.pathPoints = std::move(normalizedPoints);
            pathTube.pathClosed = closed;
            ++revision;
        }
    }

    void refreshTerrainAudio(ArtifactAbstractComposition* composition,
                             qint64 frame,
                             float fps)
    {
        if (kind != Procedural3DLayerKind::Terrain ||
            terrain.heightSource != ArtifactCore::TerrainHeightSource::AudioAmplitude) {
            return;
        }

        constexpr int kSampleRate = 48000;
        const int sampleCount = std::max(
            1,
            static_cast<int>(std::lround(
                static_cast<double>(kSampleRate) /
                std::max(0.001, static_cast<double>(fps)))));
        ArtifactCore::AudioSegment segment;
        float amplitude = 0.0f;
        const bool audioAvailable =
            composition &&
            composition->getAudio(
                segment,
                FramePosition(frame),
                sampleCount,
                kSampleRate) &&
            segment.channelCount() > 0;
        if (audioAvailable) {
            double sumSquares = 0.0;
            std::size_t valueCount = 0u;
            for (const auto& channel : segment.channelData) {
                for (const float sample : channel) {
                    const double value = static_cast<double>(sample);
                    sumSquares += value * value;
                    ++valueCount;
                }
            }
            if (valueCount > 0u) {
                amplitude = static_cast<float>(
                    std::sqrt(sumSquares / static_cast<double>(valueCount)));
            }
        }
        amplitude = std::clamp(amplitude * terrainAudioGain, 0.0f, 1.0f);
        if (std::abs(terrain.audioAmplitude - amplitude) > 1.0e-6f ||
            terrain.audioAvailable != audioAvailable) {
            terrain.audioAmplitude = amplitude;
            terrain.audioAvailable = audioAvailable;
            ++revision;
        }
    }

    void regenerate(qint64 frame, float timeSeconds, int qualityOverride)
    {
        refreshTerrainHeightSource();
        const bool hasLuminanceHeightSamples =
            terrain.heightSource ==
                ArtifactCore::TerrainHeightSource::ImageLuminance &&
            terrain.heightSampleWidth > 0 && terrain.heightSampleHeight > 0 &&
            !terrain.heightSamples.empty();
        const bool timeDependentTerrainNoise =
            kind == Procedural3DLayerKind::Terrain &&
            !hasLuminanceHeightSamples &&
            std::abs(terrain.noiseEvolution) > 1.0e-6f;
        const bool timeDependentDeform =
            deform.type == 5 && std::abs(deform.speed) > 1.0e-6f;
        const bool frameDependent =
            kind == Procedural3DLayerKind::PathTube ||
            timeDependentTerrainNoise || timeDependentDeform;
        if ((!frameDependent || cachedFrame == frame) &&
            cachedRevision == revision &&
            cachedQuality == qualityOverride) {
            return;
        }
        ArtifactCore::Procedural3DMeshData generated;
        if (kind == Procedural3DLayerKind::Terrain) {
            auto resolved = terrain;
            if (qualityOverride >= 0) {
                resolved.quality = static_cast<ArtifactCore::Procedural3DQuality>(
                    std::clamp(qualityOverride, 0, 2));
            }
            generated = ArtifactCore::Procedural3DGenerators::generateTerrain(
                resolved,
                timeSeconds);
        } else if (kind == Procedural3DLayerKind::TextExtrude) {
            auto resolved = textExtrude;
            if (qualityOverride >= 0) {
                resolved.quality = static_cast<ArtifactCore::Procedural3DQuality>(
                    std::clamp(qualityOverride, 0, 2));
            }
            generated = ArtifactCore::Procedural3DGenerators::generateTextExtrude(
                resolved,
                timeSeconds,
                &textExtrudeDiagnostics);
            if (compareTextFontFingerprints) {
                textFontIdentityUnverified =
                    !textExtrudeDiagnostics.fontIdentityComplete;
                textFontIdentityChanged = textExtrudeDiagnostics.fontIdentityComplete
                    && expectedTextFontFingerprints
                           != textExtrudeDiagnostics.resolvedFontFingerprints;
                textFontFingerprints = textFontIdentityUnverified
                    ? expectedTextFontFingerprints
                    : textExtrudeDiagnostics.resolvedFontFingerprints;
                compareTextFontFingerprints = false;
            } else {
                textFontFingerprints = textExtrudeDiagnostics.resolvedFontFingerprints;
            }
        } else {
            auto resolved = pathTube;
            if (qualityOverride >= 0) {
                resolved.quality = static_cast<ArtifactCore::Procedural3DQuality>(
                    std::clamp(qualityOverride, 0, 2));
            }
            generated = ArtifactCore::Procedural3DGenerators::generatePathTube(
                resolved,
                timeSeconds);
        }
        mesh = makeMesh(generated);
        applyDeform(generated, timeSeconds);
        material.setBaseColor(baseColor);
        const QString terrainTexturePath =
            kind == Procedural3DLayerKind::Terrain
                ? (!terrainTextureSourcePath.trimmed().isEmpty()
                       ? terrainTextureSourcePath
                       : (terrain.heightSource ==
                                  ArtifactCore::TerrainHeightSource::ImageLuminance
                              ? terrainHeightSourcePath
                              : QString{}))
                : QString{};
        if (loadedTerrainTextureSourcePath != terrainTexturePath) {
            loadedTerrainTextureSourcePath = terrainTexturePath;
            material.setBaseColorTexture(
                ArtifactCore::UniString::fromQString(terrainTexturePath));
        }
        cachedFrame = frame;
        cachedQuality = qualityOverride;
        cachedRevision = revision;
    }

    void applyDeform(const ArtifactCore::Procedural3DMeshData& generated, float timeSeconds)
    {
        if (deform.type <= 0 || deform.type > 12) {
            return;
        }
        const QVector3D center(deform.centerX, deform.centerY, deform.centerZ);
        bool applied = false;
        switch (deform.type) {
        case 1: {
            ArtifactCore::BendParams params;
            params.center = center;
            params.axis = deform.axisA;
            params.angle = deform.angle;
            applied = ArtifactCore::bendMesh(mesh, params);
            break;
        }
        case 2: {
            ArtifactCore::TwistParams params;
            params.center = center;
            params.axis = deform.axisA;
            params.angle = deform.angle;
            applied = ArtifactCore::twistMesh(mesh, params);
            break;
        }
        case 3: {
            ArtifactCore::TaperParams params;
            params.center = center;
            params.axis = deform.axisA;
            params.amount = deform.amount;
            applied = ArtifactCore::taperMesh(mesh, params);
            break;
        }
        case 4: {
            ArtifactCore::DisplaceParams params;
            params.amount = deform.amount;
            params.frequency = deform.frequency;
            params.octaves = deform.octaves;
            params.seed = static_cast<unsigned int>(deform.seed);
            params.subdivLevels = deform.subdivLevels;
            applied = ArtifactCore::displaceMesh(mesh, params);
            break;
        }
        case 5: {
            ArtifactCore::WaveParams params;
            params.center = center;
            params.direction = QVector3D(deform.dirX, deform.dirY, deform.dirZ);
            params.frequency = deform.frequency;
            params.amplitude = deform.amount;
            params.speed = deform.speed;
            params.timeSeconds = timeSeconds;
            applied = ArtifactCore::waveMesh(mesh, params);
            break;
        }
        case 6: {
            ArtifactCore::BulgeParams params;
            params.center = center;
            params.radius = deform.radius;
            params.amount = deform.amount;
            applied = ArtifactCore::bulgeMesh(mesh, params);
            break;
        }
        case 7: {
            ArtifactCore::SpherifyParams params;
            params.center = center;
            params.radius = deform.radius;
            params.amount = deform.amount;
            applied = ArtifactCore::spherifyMesh(mesh, params);
            break;
        }
        case 8: {
            ArtifactCore::ShearParams params;
            params.center = center;
            params.axis = deform.axisA;
            params.shearAxis = deform.axisB;
            params.amount = deform.amount;
            applied = ArtifactCore::shearMesh(mesh, params);
            break;
        }
        case 9: {
            ArtifactCore::PuckerParams params;
            params.center = center;
            params.radius = deform.radius;
            params.amount = deform.amount;
            applied = ArtifactCore::puckerMesh(mesh, params);
            break;
        }
        case 10: {
            ArtifactCore::StretchParams params;
            params.center = center;
            params.axis = deform.axisA;
            params.amount = deform.amount;
            applied = ArtifactCore::stretchMesh(mesh, params);
            break;
        }
        case 11: {
            ArtifactCore::NoiseParams params;
            params.amount = deform.amount;
            params.frequency = deform.frequency;
            params.octaves = deform.octaves;
            params.seed = static_cast<unsigned int>(deform.seed);
            applied = ArtifactCore::noiseMesh(mesh, params);
            break;
        }
        case 12: {
            ArtifactCore::SmoothParams params;
            params.strength = deform.strength;
            params.iterations = deform.iterations;
            applied = ArtifactCore::smoothMesh(mesh, params);
            break;
        }
        default:
            break;
        }
        if (!applied) {
            mesh = makeMesh(generated);
        }
    }

    QJsonObject toJson() const
    {
        QJsonObject terrainJson {
            {QStringLiteral("seed"), static_cast<int>(terrain.seed)},
            {QStringLiteral("heightSource"), static_cast<int>(terrain.heightSource)},
            {QStringLiteral("uvMode"), static_cast<int>(terrain.uvMode)},
            {QStringLiteral("heightSourcePath"), terrainHeightSourcePath},
            {QStringLiteral("textureSourcePath"), terrainTextureSourcePath},
            {QStringLiteral("audioGain"), terrainAudioGain},
            {QStringLiteral("columns"), terrain.columns},
            {QStringLiteral("rows"), terrain.rows},
            {QStringLiteral("sizeX"), terrain.sizeX},
            {QStringLiteral("sizeY"), terrain.sizeY},
            {QStringLiteral("height"), terrain.height},
            {QStringLiteral("noiseScale"), terrain.noiseScale},
            {QStringLiteral("noiseAmplitude"), terrain.noiseAmplitude},
            {QStringLiteral("noiseOctaves"), terrain.noiseOctaves},
            {QStringLiteral("noiseEvolution"), terrain.noiseEvolution},
            {QStringLiteral("quality"), static_cast<int>(terrain.quality)}
        };
        QJsonObject pathJson {
            {QStringLiteral("seed"), static_cast<int>(pathTube.seed)},
            {QStringLiteral("pathSource"), static_cast<int>(pathTube.pathSource)},
            {QStringLiteral("pathSourceLayerId"), pathSourceLayerId},
            {QStringLiteral("profile"), static_cast<int>(pathTube.profile)},
            {QStringLiteral("pathSamples"), pathTube.pathSamples},
            {QStringLiteral("sides"), pathTube.sides},
            {QStringLiteral("radius"), pathTube.radius},
            {QStringLiteral("taperStart"), pathTube.taperStart},
            {QStringLiteral("taperEnd"), pathTube.taperEnd},
            {QStringLiteral("twist"), pathTube.twist},
            {QStringLiteral("pathOffset"), pathTube.pathOffset},
            {QStringLiteral("repeatCount"), pathTube.repeatCount},
            {QStringLiteral("trimStart"), pathTube.trimStart},
            {QStringLiteral("trimEnd"), pathTube.trimEnd},
            {QStringLiteral("pathScale"), pathTube.pathScale},
            {QStringLiteral("noiseScale"), pathTube.noiseScale},
            {QStringLiteral("noiseAmplitude"), pathTube.noiseAmplitude},
            {QStringLiteral("quality"), static_cast<int>(pathTube.quality)}
        };
        QJsonObject textJson {
            {QStringLiteral("text"), textExtrude.text},
            {QStringLiteral("fontFamily"), textExtrude.fontFamily},
            {QStringLiteral("fontSize"), textExtrude.fontSize},
            {QStringLiteral("bold"), textExtrude.bold},
            {QStringLiteral("italic"), textExtrude.italic},
            {QStringLiteral("letterSpacing"), textExtrude.letterSpacing},
            {QStringLiteral("lineSpacing"), textExtrude.lineSpacing},
            {QStringLiteral("alignment"), static_cast<int>(textExtrude.alignment)},
            {QStringLiteral("depth"), textExtrude.depth},
            {QStringLiteral("bevelWidth"), textExtrude.bevelWidth},
            {QStringLiteral("bevelSegments"), textExtrude.bevelSegments},
            {QStringLiteral("maxGlyphCount"), static_cast<int>(textExtrude.maxGlyphCount)},
            {QStringLiteral("resolvedFontFamilies"),
             QJsonArray::fromStringList(textExtrudeDiagnostics.resolvedFontFamilies)},
            {QStringLiteral("resolvedFontFingerprints"),
             QJsonArray::fromStringList(textFontFingerprints)},
            {QStringLiteral("expectedFontFingerprints"),
             QJsonArray::fromStringList(expectedTextFontFingerprints.isEmpty()
                                            ? textFontFingerprints
                                            : expectedTextFontFingerprints)},
            {QStringLiteral("fontIdentityComplete"),
             textExtrudeDiagnostics.fontIdentityComplete},
            {QStringLiteral("fontIdentityChanged"), textFontIdentityChanged},
            {QStringLiteral("fontIdentityUnverified"), textFontIdentityUnverified},
            {QStringLiteral("missingGlyphCount"),
             static_cast<int>(textExtrudeDiagnostics.missingGlyphCount)},
            {QStringLiteral("missingGlyphLocations"),
             QJsonArray::fromStringList(textExtrudeDiagnostics.missingGlyphLocations)},
            {QStringLiteral("missingGlyphLocationsComplete"),
             textExtrudeDiagnostics.missingGlyphLocationsComplete},
            {QStringLiteral("generationStatus"),
             static_cast<int>(textExtrudeDiagnostics.status)},
            {QStringLiteral("generationMessage"),
             textExtrudeDiagnostics.message},
            {QStringLiteral("quality"), static_cast<int>(textExtrude.quality)}
        };
        QJsonObject deformJson {
            {QStringLiteral("type"), deform.type},
            {QStringLiteral("centerX"), deform.centerX},
            {QStringLiteral("centerY"), deform.centerY},
            {QStringLiteral("centerZ"), deform.centerZ},
            {QStringLiteral("axisA"), deform.axisA},
            {QStringLiteral("axisB"), deform.axisB},
            {QStringLiteral("amount"), deform.amount},
            {QStringLiteral("angle"), deform.angle},
            {QStringLiteral("frequency"), deform.frequency},
            {QStringLiteral("octaves"), deform.octaves},
            {QStringLiteral("seed"), deform.seed},
            {QStringLiteral("radius"), deform.radius},
            {QStringLiteral("dirX"), deform.dirX},
            {QStringLiteral("dirY"), deform.dirY},
            {QStringLiteral("dirZ"), deform.dirZ},
            {QStringLiteral("strength"), deform.strength},
            {QStringLiteral("iterations"), deform.iterations},
            {QStringLiteral("speed"), deform.speed},
            {QStringLiteral("subdivLevels"), deform.subdivLevels}
        };
        return {
            {QStringLiteral("version"), kSettingsVersion},
            {QStringLiteral("kind"), static_cast<int>(kind)},
            {QStringLiteral("shading"), static_cast<int>(shading)},
            {QStringLiteral("wireThickness"), wireThickness},
            {QStringLiteral("baseColor"), colorToJson(baseColor)},
            {QStringLiteral("terrain"), terrainJson},
            {QStringLiteral("pathTube"), pathJson},
            {QStringLiteral("textExtrude"), textJson},
            {QStringLiteral("deform"), deformJson}
        };
    }

    void fromJson(const QJsonObject& object)
    {
        const auto safeFinite = [](const double value, const float fallback,
                                   const float lower, const float upper) {
            return std::isfinite(value)
                ? std::clamp(static_cast<float>(value), lower, upper)
                : fallback;
        };
        kind = static_cast<Procedural3DLayerKind>(
            std::clamp(object.value(QStringLiteral("kind")).toInt(static_cast<int>(kind)), 0, 2));
        shading = static_cast<ArtifactCore::Procedural3DShading>(
            std::clamp(object.value(QStringLiteral("shading")).toInt(static_cast<int>(shading)), 0, 3));
        wireThickness = std::max(
            0.1f,
            static_cast<float>(
                object.value(QStringLiteral("wireThickness")).toDouble(wireThickness)));
        baseColor = colorFromJson(object.value(QStringLiteral("baseColor")), baseColor);

        const auto terrainJson = object.value(QStringLiteral("terrain")).toObject();
        terrain.seed = static_cast<std::uint32_t>(std::max(0, terrainJson.value(QStringLiteral("seed")).toInt(static_cast<int>(terrain.seed))));
        terrain.heightSource = static_cast<ArtifactCore::TerrainHeightSource>(
            std::clamp(terrainJson.value(QStringLiteral("heightSource")).toInt(static_cast<int>(terrain.heightSource)), 0, 2));
        terrain.uvMode = static_cast<ArtifactCore::TerrainUvMode>(
            std::clamp(terrainJson.value(QStringLiteral("uvMode")).toInt(static_cast<int>(terrain.uvMode)), 0, 2));
        terrainHeightSourcePath = terrainJson.value(QStringLiteral("heightSourcePath")).toString().trimmed().left(32768);
        terrainTextureSourcePath = terrainJson.value(QStringLiteral("textureSourcePath")).toString().trimmed().left(32768);
        terrainAudioGain = safeFinite(
            terrainJson.value(QStringLiteral("audioGain")).toDouble(terrainAudioGain),
            terrainAudioGain, 0.0f, 1000000.0f);
        terrain.columns = std::clamp(terrainJson.value(QStringLiteral("columns")).toInt(terrain.columns), 2, 4096);
        terrain.rows = std::clamp(terrainJson.value(QStringLiteral("rows")).toInt(terrain.rows), 2, 4096);
        terrain.sizeX = safeFinite(terrainJson.value(QStringLiteral("sizeX")).toDouble(terrain.sizeX), terrain.sizeX, 0.001f, 100000.0f);
        terrain.sizeY = safeFinite(terrainJson.value(QStringLiteral("sizeY")).toDouble(terrain.sizeY), terrain.sizeY, 0.001f, 100000.0f);
        terrain.height = safeFinite(terrainJson.value(QStringLiteral("height")).toDouble(terrain.height), terrain.height, 0.0f, 100000.0f);
        terrain.noiseScale = safeFinite(terrainJson.value(QStringLiteral("noiseScale")).toDouble(terrain.noiseScale), terrain.noiseScale, 0.0001f, 100000.0f);
        terrain.noiseAmplitude = safeFinite(terrainJson.value(QStringLiteral("noiseAmplitude")).toDouble(terrain.noiseAmplitude), terrain.noiseAmplitude, 0.0f, 100000.0f);
        terrain.noiseOctaves = std::clamp(terrainJson.value(QStringLiteral("noiseOctaves")).toInt(terrain.noiseOctaves), 1, 12);
        terrain.noiseEvolution = safeFinite(terrainJson.value(QStringLiteral("noiseEvolution")).toDouble(terrain.noiseEvolution), terrain.noiseEvolution, -100000.0f, 100000.0f);
        terrain.quality = static_cast<ArtifactCore::Procedural3DQuality>(
            std::clamp(terrainJson.value(QStringLiteral("quality")).toInt(static_cast<int>(terrain.quality)), 0, 2));

        const auto pathJson = object.value(QStringLiteral("pathTube")).toObject();
        pathTube.seed = static_cast<std::uint32_t>(std::max(0, pathJson.value(QStringLiteral("seed")).toInt(static_cast<int>(pathTube.seed))));
        pathTube.pathSource = static_cast<ArtifactCore::ProceduralPathSource>(
            std::clamp(pathJson.value(QStringLiteral("pathSource")).toInt(static_cast<int>(pathTube.pathSource)), 0, 1));
        pathSourceLayerId = pathJson.value(QStringLiteral("pathSourceLayerId")).toString().trimmed().left(1024);
        pathTube.profile = static_cast<ArtifactCore::ProceduralPathProfile>(
            std::clamp(pathJson.value(QStringLiteral("profile")).toInt(static_cast<int>(pathTube.profile)), 0, 1));
        pathTube.pathSamples = std::clamp(pathJson.value(QStringLiteral("pathSamples")).toInt(pathTube.pathSamples), 2, 10000);
        pathTube.sides = std::clamp(pathJson.value(QStringLiteral("sides")).toInt(pathTube.sides), 3, 256);
        pathTube.radius = safeFinite(pathJson.value(QStringLiteral("radius")).toDouble(pathTube.radius), pathTube.radius, 0.0f, 100000.0f);
        pathTube.taperStart = safeFinite(pathJson.value(QStringLiteral("taperStart")).toDouble(pathTube.taperStart), pathTube.taperStart, 0.0f, 1000.0f);
        pathTube.taperEnd = safeFinite(pathJson.value(QStringLiteral("taperEnd")).toDouble(pathTube.taperEnd), pathTube.taperEnd, 0.0f, 1000.0f);
        pathTube.twist = safeFinite(pathJson.value(QStringLiteral("twist")).toDouble(pathTube.twist), pathTube.twist, -100000.0f, 100000.0f);
        pathTube.pathOffset = safeFinite(pathJson.value(QStringLiteral("pathOffset")).toDouble(pathTube.pathOffset), pathTube.pathOffset, -100000.0f, 100000.0f);
        pathTube.repeatCount = safeFinite(pathJson.value(QStringLiteral("repeatCount")).toDouble(pathTube.repeatCount), pathTube.repeatCount, 0.001f, 100000.0f);
        pathTube.trimStart = safeFinite(pathJson.value(QStringLiteral("trimStart")).toDouble(pathTube.trimStart), pathTube.trimStart, 0.0f, 1.0f);
        pathTube.trimEnd = safeFinite(pathJson.value(QStringLiteral("trimEnd")).toDouble(pathTube.trimEnd), pathTube.trimEnd, 0.0f, 1.0f);
        pathTube.pathScale = safeFinite(pathJson.value(QStringLiteral("pathScale")).toDouble(pathTube.pathScale), pathTube.pathScale, 0.001f, 100000.0f);
        pathTube.noiseScale = safeFinite(pathJson.value(QStringLiteral("noiseScale")).toDouble(pathTube.noiseScale), pathTube.noiseScale, 0.0001f, 100000.0f);
        pathTube.noiseAmplitude = safeFinite(pathJson.value(QStringLiteral("noiseAmplitude")).toDouble(pathTube.noiseAmplitude), pathTube.noiseAmplitude, 0.0f, 100000.0f);
        pathTube.quality = static_cast<ArtifactCore::Procedural3DQuality>(
            std::clamp(pathJson.value(QStringLiteral("quality")).toInt(static_cast<int>(pathTube.quality)), 0, 2));

        const auto textJson = object.value(QStringLiteral("textExtrude")).toObject();
        textExtrude.text = textJson.value(QStringLiteral("text"))
            .toString(textExtrude.text).left(65536);
        textExtrude.fontFamily = textJson.value(QStringLiteral("fontFamily")).toString(textExtrude.fontFamily).trimmed().left(256);
        textExtrude.fontSize = std::clamp(textJson.value(QStringLiteral("fontSize")).toInt(textExtrude.fontSize), 1, 1000);
        textExtrude.bold = textJson.value(QStringLiteral("bold")).toBool(textExtrude.bold);
        textExtrude.italic = textJson.value(QStringLiteral("italic")).toBool(textExtrude.italic);
        textExtrude.letterSpacing = safeFinite(
            textJson.value(QStringLiteral("letterSpacing")).toDouble(textExtrude.letterSpacing),
            textExtrude.letterSpacing, -1000.0f, 1000.0f);
        textExtrude.lineSpacing = safeFinite(
            textJson.value(QStringLiteral("lineSpacing")).toDouble(textExtrude.lineSpacing),
            textExtrude.lineSpacing, 0.25f, 4.0f);
        textExtrude.alignment = static_cast<ArtifactCore::TextExtrudeAlignment>(
            std::clamp(textJson.value(QStringLiteral("alignment")).toInt(
                           static_cast<int>(textExtrude.alignment)),
                       0, 2));
        textExtrude.depth = safeFinite(textJson.value(QStringLiteral("depth")).toDouble(textExtrude.depth), textExtrude.depth, 0.0f, 100000.0f);
        textExtrude.bevelWidth = safeFinite(textJson.value(QStringLiteral("bevelWidth")).toDouble(textExtrude.bevelWidth), textExtrude.bevelWidth, 0.0f, 100000.0f);
        textExtrude.bevelSegments = std::clamp(textJson.value(QStringLiteral("bevelSegments")).toInt(textExtrude.bevelSegments), 1, 8);
        textExtrude.maxGlyphCount = static_cast<std::uint32_t>(std::clamp(
            textJson.value(QStringLiteral("maxGlyphCount")).toInt(
                static_cast<int>(textExtrude.maxGlyphCount)),
            1, 16384));
        bool fontMetadataTruncated = false;
        const auto readBoundedStringArray = [&textJson](
            const QString& key, const qsizetype maxCount, const qsizetype maxLength,
            bool* wasTruncated) {
            QStringList strings;
            const QJsonValue arrayValue = textJson.value(key);
            if (!arrayValue.isArray()) {
                if (!arrayValue.isUndefined()) *wasTruncated = true;
                return strings;
            }
            const QJsonArray values = arrayValue.toArray();
            if (values.size() > maxCount) *wasTruncated = true;
            const qsizetype count = std::min(values.size(), maxCount);
            strings.reserve(count);
            for (qsizetype index = 0; index < count; ++index) {
                const QJsonValue value = values.at(index);
                if (!value.isString()) {
                    *wasTruncated = true;
                    continue;
                }
                QString string = value.toString();
                if (string.size() > maxLength) {
                    string = string.left(maxLength);
                    *wasTruncated = true;
                }
                strings.push_back(std::move(string));
            }
            return strings;
        };
        textExtrudeDiagnostics.resolvedFontFamilies = readBoundedStringArray(
            QStringLiteral("resolvedFontFamilies"), 64, 256,
            &fontMetadataTruncated);
        std::sort(textExtrudeDiagnostics.resolvedFontFamilies.begin(),
                  textExtrudeDiagnostics.resolvedFontFamilies.end());
        textExtrudeDiagnostics.fontIdentityComplete = textJson.value(
            QStringLiteral("fontIdentityComplete")).toBool(false)
            && !fontMetadataTruncated;
        textExtrudeDiagnostics.missingGlyphCount = static_cast<std::uint32_t>(
            std::clamp(textJson.value(QStringLiteral("missingGlyphCount")).toInt(0),
                       0, 16384));
        bool missingGlyphLocationsTruncated = false;
        textExtrudeDiagnostics.missingGlyphLocations = readBoundedStringArray(
            QStringLiteral("missingGlyphLocations"), 128, 128,
            &missingGlyphLocationsTruncated);
        textExtrudeDiagnostics.missingGlyphLocationsComplete = textJson.value(
            QStringLiteral("missingGlyphLocationsComplete")).toBool(true)
            && !missingGlyphLocationsTruncated;
        textExtrudeDiagnostics.status = static_cast<ArtifactCore::Procedural3DGenerationStatus>(
            std::clamp(textJson.value(QStringLiteral("generationStatus")).toInt(0), 0, 6));
        textExtrudeDiagnostics.message = textJson.value(
            QStringLiteral("generationMessage")).toString().left(2048);
        textFontFingerprints = readBoundedStringArray(
            QStringLiteral("resolvedFontFingerprints"), 64, 512,
            &fontMetadataTruncated);
        expectedTextFontFingerprints = readBoundedStringArray(
            QStringLiteral("expectedFontFingerprints"), 64, 512,
            &fontMetadataTruncated);
        std::sort(textFontFingerprints.begin(), textFontFingerprints.end());
        std::sort(expectedTextFontFingerprints.begin(),
                  expectedTextFontFingerprints.end());
        if (fontMetadataTruncated) {
            textExtrudeDiagnostics.fontIdentityComplete = false;
        }
        if (expectedTextFontFingerprints.isEmpty()) {
            expectedTextFontFingerprints = textFontFingerprints;
        }
        compareTextFontFingerprints = !expectedTextFontFingerprints.isEmpty()
            && !fontMetadataTruncated;
        textFontIdentityChanged = !fontMetadataTruncated && textJson.value(
            QStringLiteral("fontIdentityChanged")).toBool(false);
        textFontIdentityUnverified = fontMetadataTruncated || textJson.value(
            QStringLiteral("fontIdentityUnverified")).toBool(false);
        textExtrudeDiagnostics.missingGlyphLocationsComplete =
            textExtrudeDiagnostics.missingGlyphLocationsComplete
            && textExtrudeDiagnostics.missingGlyphLocations.size()
                >= static_cast<qsizetype>(textExtrudeDiagnostics.missingGlyphCount);
        textExtrude.quality = static_cast<ArtifactCore::Procedural3DQuality>(
            std::clamp(textJson.value(QStringLiteral("quality")).toInt(static_cast<int>(textExtrude.quality)), 0, 2));

        const auto deformJson = object.value(QStringLiteral("deform")).toObject();
        deform.type = std::clamp(deformJson.value(QStringLiteral("type")).toInt(deform.type), 0, 12);
        deform.centerX = safeFinite(deformJson.value(QStringLiteral("centerX")).toDouble(deform.centerX), deform.centerX, -100000.0f, 100000.0f);
        deform.centerY = safeFinite(deformJson.value(QStringLiteral("centerY")).toDouble(deform.centerY), deform.centerY, -100000.0f, 100000.0f);
        deform.centerZ = safeFinite(deformJson.value(QStringLiteral("centerZ")).toDouble(deform.centerZ), deform.centerZ, -100000.0f, 100000.0f);
        deform.axisA = std::clamp(deformJson.value(QStringLiteral("axisA")).toInt(deform.axisA), 0, 2);
        deform.axisB = std::clamp(deformJson.value(QStringLiteral("axisB")).toInt(deform.axisB), 0, 2);
        deform.amount = safeFinite(deformJson.value(QStringLiteral("amount")).toDouble(deform.amount), deform.amount, -100000.0f, 100000.0f);
        deform.angle = safeFinite(deformJson.value(QStringLiteral("angle")).toDouble(deform.angle), deform.angle, -100000.0f, 100000.0f);
        deform.frequency = safeFinite(deformJson.value(QStringLiteral("frequency")).toDouble(deform.frequency), deform.frequency, 0.0f, 100000.0f);
        deform.octaves = std::clamp(deformJson.value(QStringLiteral("octaves")).toInt(deform.octaves), 1, 8);
        deform.seed = std::max(0, deformJson.value(QStringLiteral("seed")).toInt(deform.seed));
        deform.radius = safeFinite(deformJson.value(QStringLiteral("radius")).toDouble(deform.radius), deform.radius, 0.0f, 100000.0f);
        deform.dirX = safeFinite(deformJson.value(QStringLiteral("dirX")).toDouble(deform.dirX), deform.dirX, -100000.0f, 100000.0f);
        deform.dirY = safeFinite(deformJson.value(QStringLiteral("dirY")).toDouble(deform.dirY), deform.dirY, -100000.0f, 100000.0f);
        deform.dirZ = safeFinite(deformJson.value(QStringLiteral("dirZ")).toDouble(deform.dirZ), deform.dirZ, -100000.0f, 100000.0f);
        deform.strength = safeFinite(deformJson.value(QStringLiteral("strength")).toDouble(deform.strength), deform.strength, 0.0f, 1.0f);
        deform.iterations = std::clamp(deformJson.value(QStringLiteral("iterations")).toInt(deform.iterations), 1, 100);
        deform.speed = safeFinite(deformJson.value(QStringLiteral("speed")).toDouble(deform.speed), deform.speed, -100000.0f, 100000.0f);
        deform.subdivLevels = std::clamp(deformJson.value(QStringLiteral("subdivLevels")).toInt(deform.subdivLevels), 0, 3);
        invalidate();
        refreshTerrainHeightSource();
    }
};

ArtifactProcedural3DLayer::ArtifactProcedural3DLayer(Procedural3DLayerKind kind)
    : impl_(new Impl())
{
    impl_->kind = kind;
    impl_->terrain = ArtifactCore::Procedural3DGenerators::makeTerrainPreset();
    impl_->pathTube = ArtifactCore::Procedural3DGenerators::makePathTubePreset();
    impl_->textExtrude = ArtifactCore::Procedural3DGenerators::makeTextExtrudePreset();
    impl_->baseColor = kind == Procedural3DLayerKind::Terrain
        ? QColor(86, 205, 179)
        : (kind == Procedural3DLayerKind::PathTube
            ? QColor(255, 89, 140)
            : QColor(255, 196, 66));
    setIs3D(true);
    setSourceSize(Size_2D(1000, 1000));
}

ArtifactProcedural3DLayer::~ArtifactProcedural3DLayer()
{
    delete impl_;
}

Procedural3DLayerKind ArtifactProcedural3DLayer::generatorKind() const
{
    return impl_->kind;
}

void ArtifactProcedural3DLayer::setGeneratorKind(Procedural3DLayerKind kind)
{
    if (impl_->kind == kind) {
        return;
    }
    impl_->kind = kind;
    impl_->invalidate();
    setDirty();
    Q_EMIT changed();
}

void ArtifactProcedural3DLayer::draw(ArtifactIRenderer* renderer)
{
    drawResolved(renderer, -1);
}

void ArtifactProcedural3DLayer::drawLOD(ArtifactIRenderer* renderer, DetailLevel lod)
{
    const int quality = lod == DetailLevel::Low
        ? static_cast<int>(ArtifactCore::Procedural3DQuality::Draft)
        : (lod == DetailLevel::Medium
               ? static_cast<int>(ArtifactCore::Procedural3DQuality::Preview)
               : static_cast<int>(ArtifactCore::Procedural3DQuality::Full));
    drawResolved(renderer, quality);
}

void ArtifactProcedural3DLayer::drawResolved(ArtifactIRenderer* renderer,
                                             int qualityOverride)
{
    if (!renderer || !isVisible()) {
        return;
    }
    const qint64 frame = currentFrame();
    auto* composition = dynamic_cast<ArtifactAbstractComposition*>(compositionObject());
    const float fps = composition
        ? std::max(0.001f, static_cast<float>(composition->frameRate().framerate()))
        : 30.0f;
    const float timeSeconds = static_cast<float>(frame) / fps;
    impl_->refreshPathSource(composition, frame);
    impl_->refreshTerrainAudio(composition, frame, fps);
    impl_->regenerate(frame, timeSeconds, qualityOverride);
    if (!impl_->mesh.isValid()) {
        return;
    }

    QMatrix4x4 model;
    model.setToIdentity();
    const auto& transform = transform3D();
    const RationalTime frameTime(frame, static_cast<int64_t>(std::lround(fps)));
    const auto snapshot = transform.snapshotAt(frameTime);
    model.translate(snapshot.positionX, snapshot.positionY, snapshot.positionZ);
    model.rotate(snapshot.rotationX, 1.0f, 0.0f, 0.0f);
    model.rotate(snapshot.rotationY, 0.0f, 1.0f, 0.0f);
    model.rotate(snapshot.rotationZ, 0.0f, 0.0f, 1.0f);
    model.scale(snapshot.scaleX, snapshot.scaleY, snapshot.scaleZ);
    model.translate(-snapshot.anchorX, -snapshot.anchorY, -snapshot.anchorZ);

    if (impl_->shading == ArtifactCore::Procedural3DShading::Wire) {
        const auto positions = impl_->mesh.vertexAttributes().get<QVector3D>("position");
        if (!positions) {
            return;
        }
        const FloatColor color {
            impl_->baseColor.redF(),
            impl_->baseColor.greenF(),
            impl_->baseColor.blueF(),
            opacity() * impl_->baseColor.alphaF()
        };
        for (int polygon = 0; polygon < impl_->mesh.polygonCount(); ++polygon) {
            const auto indices = impl_->mesh.getPolygonVertices(polygon);
            for (int edge = 0; edge < indices.size(); ++edge) {
                const auto a = model.map((*positions)[indices[edge]]);
                const auto b = model.map((*positions)[indices[(edge + 1) % indices.size()]]);
                renderer->draw3DLine({a.x(), a.y(), a.z()},
                                     {b.x(), b.y(), b.z()},
                                     color,
                                     impl_->wireThickness);
            }
        }
        const auto size = sourceSize();
        drawFractureOverlay(renderer, model, QSizeF(size.width, size.height), opacity());
        return;
    }

    renderer->drawMesh(QStringLiteral("procedural3d:%1").arg(id().toString()),
                       impl_->mesh,
                       impl_->material,
                       model,
                       opacity(),
                       static_cast<int>(impl_->shading));
    drawCloth3DWireOverlay(this, renderer, model, opacity(), impl_->wireThickness);

    const auto size = sourceSize();
    drawFractureOverlay(renderer, model, QSizeF(size.width, size.height), opacity());
}

QRectF ArtifactProcedural3DLayer::localBounds() const
{
    // Deformed meshes report their regenerated bounds (updated by the deform
    // pass); the analytic per-kind rect below is the pre-deform fallback.
    if (impl_->deform.type > 0 && impl_->mesh.isValid()) {
        const QVector3D boxMin = impl_->mesh.boundingBoxMin();
        const QVector3D boxMax = impl_->mesh.boundingBoxMax();
        if (boxMax.x() > boxMin.x() && boxMax.y() > boxMin.y()) {
            return QRectF(boxMin.x(), boxMin.y(),
                          boxMax.x() - boxMin.x(), boxMax.y() - boxMin.y());
        }
    }
    if (impl_->kind == Procedural3DLayerKind::Terrain) {
        return QRectF(-impl_->terrain.sizeX * 0.5f,
                      -impl_->terrain.sizeY * 0.5f,
                      impl_->terrain.sizeX,
                      impl_->terrain.sizeY);
    }
    if (impl_->kind == Procedural3DLayerKind::TextExtrude) {
        QFont font(impl_->textExtrude.fontFamily);
        font.setPointSize(std::clamp(impl_->textExtrude.fontSize, 1, 1000));
        font.setBold(impl_->textExtrude.bold);
        font.setItalic(impl_->textExtrude.italic);
        const QFontMetricsF metrics(font);
        const QStringList lines = impl_->textExtrude.text.split(QChar(u'\n'));
        qreal width = 0.0;
        for (const QString& line : lines) {
            width = std::max(width, static_cast<qreal>(metrics.horizontalAdvance(line)));
        }
        const qreal height = static_cast<qreal>(std::max<qsizetype>(1, lines.size())) *
                             metrics.lineSpacing();
        return QRectF(-width * 0.5, -height * 0.5, width, height);
    }
    const float extent = impl_->pathTube.pathScale + impl_->pathTube.radius;
    return QRectF(-extent, -extent, extent * 2.0f, extent * 2.0f);
}

QString ArtifactProcedural3DLayer::debugState() const
{
    const QString sourceState = impl_->kind == Procedural3DLayerKind::Terrain
        ? (impl_->terrain.heightSource == ArtifactCore::TerrainHeightSource::ImageLuminance
                ? (impl_->terrain.heightSamples.empty()
                       ? QStringLiteral("image-missing")
                       : QStringLiteral("image-loaded"))
                : (impl_->terrain.heightSource == ArtifactCore::TerrainHeightSource::AudioAmplitude
                       ? (impl_->terrain.audioAvailable
                              ? QStringLiteral("audio:%1").arg(
                                    impl_->terrain.audioAmplitude,
                                    0,
                                    'f',
                                    3)
                              : QStringLiteral("audio-missing:fallback-noise"))
                       : QStringLiteral("noise")))
        : (impl_->kind == Procedural3DLayerKind::TextExtrude
                ? QStringLiteral("text-status:%1;font:%2;missing-glyphs:%3;font-identity:%4")
                      .arg(static_cast<int>(impl_->textExtrudeDiagnostics.status))
                      .arg(impl_->textExtrudeDiagnostics.resolvedFontFamilies.join(
                          QStringLiteral(", ")))
                      .arg(impl_->textExtrudeDiagnostics.missingGlyphCount)
                      .arg(impl_->textFontIdentityChanged
                               ? QStringLiteral("changed")
                               : (impl_->textFontIdentityUnverified
                                      ? QStringLiteral("unverified")
                                      : (impl_->textExtrudeDiagnostics.fontIdentityComplete
                                             ? QStringLiteral("verified")
                                             : QStringLiteral("pending"))))
                : (impl_->pathTube.pathSource == ArtifactCore::ProceduralPathSource::ControlPoints
                       ? (impl_->pathTube.pathPoints.size() >= 2u
                              ? QStringLiteral("layer-path-loaded")
                              : QStringLiteral("layer-path-missing"))
                       : QStringLiteral("parametric")));
    return QStringLiteral("Procedural3DLayer{kind=%1 frame=%2 vertices=%3 polygons=%4 quality=%5 shading=%6 source=%7}")
        .arg(impl_->kind == Procedural3DLayerKind::Terrain
                 ? QStringLiteral("terrain")
                 : (impl_->kind == Procedural3DLayerKind::TextExtrude
                        ? QStringLiteral("textExtrude")
                        : QStringLiteral("pathTube")))
        .arg(impl_->cachedFrame)
        .arg(impl_->mesh.vertexCount())
        .arg(impl_->mesh.polygonCount())
        .arg(impl_->cachedQuality >= 0
                 ? impl_->cachedQuality
                 : static_cast<int>(impl_->kind == Procedural3DLayerKind::Terrain
                                        ? impl_->terrain.quality
                                        : (impl_->kind == Procedural3DLayerKind::TextExtrude
                                               ? impl_->textExtrude.quality
                                               : impl_->pathTube.quality)))
        .arg(static_cast<int>(impl_->shading))
        .arg(sourceState);
}

void ArtifactProcedural3DLayer::loadPreset(const QString& presetName)
{
    const QString preset = presetName.trimmed().toLower();
    if (preset == QStringLiteral("lowpolyterrain")) {
        impl_->kind = Procedural3DLayerKind::Terrain;
        impl_->terrain = ArtifactCore::Procedural3DGenerators::makeTerrainPreset(
            1u,
            ArtifactCore::Procedural3DQuality::Draft);
        impl_->terrain.columns = 28;
        impl_->terrain.rows = 18;
        impl_->terrain.height = 2.8f;
        impl_->terrain.noiseScale = 0.7f;
        impl_->baseColor = QColor(205, 189, 126);
        impl_->shading = ArtifactCore::Procedural3DShading::Solid;
    } else if (preset == QStringLiteral("wirelandscape")) {
        impl_->kind = Procedural3DLayerKind::Terrain;
        impl_->terrain = ArtifactCore::Procedural3DGenerators::makeTerrainPreset(
            17u,
            ArtifactCore::Procedural3DQuality::Preview);
        impl_->terrain.sizeX = 14.0f;
        impl_->terrain.sizeY = 8.0f;
        impl_->terrain.height = 2.4f;
        impl_->baseColor = QColor(76, 232, 198);
        impl_->shading = ArtifactCore::Procedural3DShading::Wire;
    } else if (preset == QStringLiteral("softclothwave")) {
        impl_->kind = Procedural3DLayerKind::Terrain;
        impl_->terrain = ArtifactCore::Procedural3DGenerators::makeTerrainPreset(
            41u,
            ArtifactCore::Procedural3DQuality::Full);
        impl_->terrain.height = 0.65f;
        impl_->terrain.noiseScale = 0.38f;
        impl_->terrain.noiseOctaves = 3;
        impl_->terrain.noiseEvolution = 0.18f;
        impl_->baseColor = QColor(237, 174, 139);
        impl_->shading = ArtifactCore::Procedural3DShading::Lit;
    } else if (preset == QStringLiteral("neonpathtube")) {
        impl_->kind = Procedural3DLayerKind::PathTube;
        impl_->pathTube = ArtifactCore::Procedural3DGenerators::makePathTubePreset(
            9u,
            ArtifactCore::Procedural3DQuality::Preview);
        impl_->pathTube.profile = ArtifactCore::ProceduralPathProfile::Tube;
        impl_->pathTube.radius = 0.11f;
        impl_->pathTube.repeatCount = 1.7f;
        impl_->pathTube.noiseAmplitude = 0.12f;
        impl_->baseColor = QColor(255, 67, 149);
        impl_->shading = ArtifactCore::Procedural3DShading::Lit;
    } else if (preset == QStringLiteral("ribbontrail")) {
        impl_->kind = Procedural3DLayerKind::PathTube;
        impl_->pathTube = ArtifactCore::Procedural3DGenerators::makePathTubePreset(
            23u,
            ArtifactCore::Procedural3DQuality::Preview);
        impl_->pathTube.profile = ArtifactCore::ProceduralPathProfile::Ribbon;
        impl_->pathTube.radius = 0.28f;
        impl_->pathTube.taperEnd = 0.05f;
        impl_->pathTube.twist = 5.0f;
        impl_->pathTube.repeatCount = 0.8f;
        impl_->baseColor = QColor(255, 190, 68);
        impl_->shading = ArtifactCore::Procedural3DShading::Solid;
    } else if (preset == QStringLiteral("beveledtext3d")) {
        impl_->kind = Procedural3DLayerKind::TextExtrude;
        impl_->textExtrude = ArtifactCore::Procedural3DGenerators::makeTextExtrudePreset(
            ArtifactCore::Procedural3DQuality::Preview);
        impl_->baseColor = QColor(255, 196, 66);
        impl_->shading = ArtifactCore::Procedural3DShading::Lit;
    } else if (preset == QStringLiteral("rippletext3d")) {
        impl_->kind = Procedural3DLayerKind::TextExtrude;
        impl_->textExtrude = ArtifactCore::Procedural3DGenerators::makeTextExtrudePreset(
            ArtifactCore::Procedural3DQuality::Preview);
        impl_->textExtrude.text = QStringLiteral("WAVE");
        impl_->deform.type = 5;
        impl_->deform.amount = 6.0f;
        impl_->deform.frequency = 0.05f;
        impl_->deform.speed = 2.0f;
        impl_->baseColor = QColor(86, 205, 255);
        impl_->shading = ArtifactCore::Procedural3DShading::Lit;
    } else {
        return;
    }
    impl_->invalidate();
    setDirty();
    Q_EMIT changed();
}

QStringList ArtifactProcedural3DLayer::availablePresets() const
{
    return {
        QStringLiteral("lowPolyTerrain"),
        QStringLiteral("wireLandscape"),
        QStringLiteral("softClothWave"),
        QStringLiteral("neonPathTube"),
        QStringLiteral("ribbonTrail"),
        QStringLiteral("beveledText3D"),
        QStringLiteral("rippleText3D")
    };
}

QJsonObject ArtifactProcedural3DLayer::toJson() const
{
    QJsonObject json = ArtifactAbstractLayer::toJson();
    json[QStringLiteral("type")] = static_cast<int>(LayerType::Procedural3D);
    json[QStringLiteral("layerType")] = QStringLiteral("Procedural3DLayer");
    json[QStringLiteral("isProcedural3DLayer")] = true;
    json[QStringLiteral("procedural3D")] = impl_->toJson();
    return json;
}

ArtifactAbstractLayerPtr ArtifactProcedural3DLayer::fromJson(const QJsonObject& object)
{
    auto layer = ArtifactCore::makeShared<ArtifactProcedural3DLayer>();
    layer->fromJsonProperties(object);
    return layer;
}

void ArtifactProcedural3DLayer::fromJsonProperties(const QJsonObject& object)
{
    ArtifactAbstractLayer::fromJsonProperties(object);
    const auto settings = object.value(QStringLiteral("procedural3D"));
    if (settings.isObject()) {
        impl_->fromJson(settings.toObject());
    }
}

std::vector<ArtifactCore::PropertyGroup> ArtifactProcedural3DLayer::getLayerPropertyGroups() const
{
    auto groups = ArtifactAbstractLayer::getLayerPropertyGroups();
    auto property = [this](const QString& path, ArtifactCore::PropertyType type,
                           const QVariant& value, int priority) {
        return persistentLayerProperty(path, type, value, priority);
    };

    ArtifactCore::PropertyGroup generator(QStringLiteral("Geometry"));
    auto kindProperty = property(QStringLiteral("procedural.kind"), ArtifactCore::PropertyType::Integer,
                                 static_cast<int>(impl_->kind), -250);
    kindProperty->setTooltip(QStringLiteral("0=Terrain, 1=Path Tube, 2=Text Extrude"));
    generator.addProperty(kindProperty);
    if (impl_->kind == Procedural3DLayerKind::Terrain) {
        generator.addProperty(property(QStringLiteral("terrain.columns"), ArtifactCore::PropertyType::Integer, impl_->terrain.columns, -249));
        generator.addProperty(property(QStringLiteral("terrain.rows"), ArtifactCore::PropertyType::Integer, impl_->terrain.rows, -248));
        generator.addProperty(property(QStringLiteral("terrain.sizeX"), ArtifactCore::PropertyType::Float, impl_->terrain.sizeX, -247));
        generator.addProperty(property(QStringLiteral("terrain.sizeY"), ArtifactCore::PropertyType::Float, impl_->terrain.sizeY, -246));
        generator.addProperty(property(QStringLiteral("terrain.height"), ArtifactCore::PropertyType::Float, impl_->terrain.height, -245));
        generator.addProperty(property(QStringLiteral("terrain.seed"), ArtifactCore::PropertyType::Integer, static_cast<int>(impl_->terrain.seed), -244));
        auto heightSourceProperty = property(
            QStringLiteral("terrain.heightSource"),
            ArtifactCore::PropertyType::Integer,
            static_cast<int>(impl_->terrain.heightSource),
            -243);
        heightSourceProperty->setDisplayLabel(QStringLiteral("Height Source"));
        heightSourceProperty->setTooltip(
            QStringLiteral("0=Noise, 1=Image Luminance, 2=Composition Audio. "
                           "Image luminance creates a height field from a grayscale map or the source image."));
        generator.addProperty(heightSourceProperty);
        auto heightSourcePathProperty = property(
            QStringLiteral("terrain.heightSourcePath"),
            ArtifactCore::PropertyType::String,
            impl_->terrainHeightSourcePath,
            -242);
        heightSourcePathProperty->setDisplayLabel(
            QStringLiteral("Height Map / Source Image"));
        heightSourcePathProperty->setTooltip(QStringLiteral(
            "For Image Luminance, white raises the terrain and black lowers it. "
            "If no color texture is set, this image is also used on the surface."));
        generator.addProperty(heightSourcePathProperty);
        auto textureSourcePathProperty = property(
            QStringLiteral("terrain.textureSourcePath"),
            ArtifactCore::PropertyType::String,
            impl_->terrainTextureSourcePath,
            -241);
        textureSourcePathProperty->setDisplayLabel(
            QStringLiteral("Color Image (optional)"));
        textureSourcePathProperty->setTooltip(QStringLiteral(
            "Optional surface image. Leave empty to use the height source image."));
        generator.addProperty(textureSourcePathProperty);
        generator.addProperty(property(QStringLiteral("terrain.audioGain"), ArtifactCore::PropertyType::Float, impl_->terrainAudioGain, -240));
        generator.addProperty(property(QStringLiteral("terrain.uvMode"), ArtifactCore::PropertyType::Integer, static_cast<int>(impl_->terrain.uvMode), -239));
    } else if (impl_->kind == Procedural3DLayerKind::TextExtrude) {
        generator.addProperty(property(QStringLiteral("text.value"), ArtifactCore::PropertyType::String, impl_->textExtrude.text, -249));
        auto fontFamilyProperty = property(
            QStringLiteral("text.fontFamily"),
            ArtifactCore::PropertyType::String,
            impl_->textExtrude.fontFamily,
            -248);
        QStringList fontNotes;
        if (impl_->textExtrudeDiagnostics.status
            != ArtifactCore::Procedural3DGenerationStatus::Success) {
            fontNotes.push_back(impl_->textExtrudeDiagnostics.message.isEmpty()
                ? QStringLiteral("Text mesh generation reported a problem.")
                : impl_->textExtrudeDiagnostics.message);
        }
        if (impl_->textExtrudeDiagnostics.missingGlyphCount > 0u) {
            constexpr qsizetype kVisibleMissingGlyphs = 8;
            QStringList missingGlyphSummary =
                impl_->textExtrudeDiagnostics.missingGlyphLocations.mid(
                    0, kVisibleMissingGlyphs);
            if (!impl_->textExtrudeDiagnostics.missingGlyphLocationsComplete) {
                missingGlyphSummary.push_back(QStringLiteral("some source positions unavailable"));
            }
            if (impl_->textExtrudeDiagnostics.missingGlyphCount
                > static_cast<std::uint32_t>(kVisibleMissingGlyphs)) {
                missingGlyphSummary.push_back(QStringLiteral("and %1 more")
                    .arg(impl_->textExtrudeDiagnostics.missingGlyphCount
                         - static_cast<std::uint32_t>(kVisibleMissingGlyphs)));
            }
            fontNotes.push_back(QStringLiteral("Missing glyphs (%1): %2")
                .arg(impl_->textExtrudeDiagnostics.missingGlyphCount)
                .arg(missingGlyphSummary.join(QStringLiteral(", "))));
        }
        if (!impl_->textExtrudeDiagnostics.resolvedFontFamilies.isEmpty()) {
            fontNotes.push_back(QStringLiteral("Resolved fonts: %1")
                .arg(impl_->textExtrudeDiagnostics.resolvedFontFamilies.join(
                    QStringLiteral(", "))));
        }
        if (impl_->textFontIdentityChanged) {
            fontNotes.push_back(QStringLiteral(
                "The resolved font identity differs from the saved project snapshot."));
        } else if (impl_->textFontIdentityUnverified) {
            fontNotes.push_back(QStringLiteral(
                "The resolved font identity could not be verified."));
        } else if (impl_->textExtrudeDiagnostics.fontIdentityComplete) {
            fontNotes.push_back(QStringLiteral(
                "Resolved font-table SHA-256 fingerprints are recorded."));
        } else if (!impl_->textExtrudeDiagnostics.resolvedFontFamilies.isEmpty()) {
            fontNotes.push_back(QStringLiteral(
                "Resolved font-table SHA-256 fingerprints are unavailable."));
        }
        if (fontNotes.isEmpty()) {
            fontNotes.push_back(QStringLiteral(
                "Generate the text mesh to inspect resolved fonts and glyph coverage."));
        }
        fontFamilyProperty->setInlineHelp(fontNotes.join(QStringLiteral(" · ")));
        fontFamilyProperty->setTooltip(fontNotes.join(QLatin1Char('\n')));
        generator.addProperty(fontFamilyProperty);
        generator.addProperty(property(QStringLiteral("text.fontSize"), ArtifactCore::PropertyType::Integer, impl_->textExtrude.fontSize, -247));
        generator.addProperty(property(QStringLiteral("text.bold"), ArtifactCore::PropertyType::Boolean, impl_->textExtrude.bold, -246));
        generator.addProperty(property(QStringLiteral("text.italic"), ArtifactCore::PropertyType::Boolean, impl_->textExtrude.italic, -245));
        auto letterSpacingProperty = property(
            QStringLiteral("text.letterSpacing"),
            ArtifactCore::PropertyType::Float,
            impl_->textExtrude.letterSpacing,
            -244);
        letterSpacingProperty->setDisplayLabel(QStringLiteral("Letter Spacing"));
        letterSpacingProperty->setUnit(QStringLiteral("px"));
        letterSpacingProperty->setTooltip(QStringLiteral("Additional spacing applied between shaped glyphs."));
        letterSpacingProperty->setHardRange(-1000.0, 1000.0);
        generator.addProperty(letterSpacingProperty);
        auto lineSpacingProperty = property(
            QStringLiteral("text.lineSpacing"),
            ArtifactCore::PropertyType::Float,
            impl_->textExtrude.lineSpacing,
            -243);
        lineSpacingProperty->setDisplayLabel(QStringLiteral("Line Spacing"));
        lineSpacingProperty->setUnit(QStringLiteral("×"));
        lineSpacingProperty->setTooltip(QStringLiteral("Multiplier applied to the font's natural line spacing."));
        lineSpacingProperty->setHardRange(0.25, 4.0);
        generator.addProperty(lineSpacingProperty);
        auto alignmentProperty = property(
            QStringLiteral("text.alignment"),
            ArtifactCore::PropertyType::Integer,
            static_cast<int>(impl_->textExtrude.alignment),
            -242);
        alignmentProperty->setDisplayLabel(QStringLiteral("Alignment"));
        alignmentProperty->setTooltip(QStringLiteral("0=Left, 1=Center, 2=Right"));
        alignmentProperty->setHardRange(0, 2);
        generator.addProperty(alignmentProperty);
        generator.addProperty(property(QStringLiteral("text.depth"), ArtifactCore::PropertyType::Float, impl_->textExtrude.depth, -241));
        generator.addProperty(property(QStringLiteral("text.bevelWidth"), ArtifactCore::PropertyType::Float, impl_->textExtrude.bevelWidth, -240));
        generator.addProperty(property(QStringLiteral("text.bevelSegments"), ArtifactCore::PropertyType::Integer, impl_->textExtrude.bevelSegments, -239));
        auto maxGlyphCountProperty = property(
            QStringLiteral("text.maxGlyphCount"),
            ArtifactCore::PropertyType::Integer,
            static_cast<int>(impl_->textExtrude.maxGlyphCount),
            -238);
        maxGlyphCountProperty->setDisplayLabel(QStringLiteral("Maximum Glyphs"));
        maxGlyphCountProperty->setTooltip(QStringLiteral(
            "Upper bound for shaped glyphs in this extrusion (1–16,384)."));
        maxGlyphCountProperty->setHardRange(1, 16384);
        generator.addProperty(maxGlyphCountProperty);
    } else {
        auto pathSourceProperty = property(
            QStringLiteral("path.source"),
            ArtifactCore::PropertyType::Integer,
            static_cast<int>(impl_->pathTube.pathSource),
            -250);
        pathSourceProperty->setTooltip(
            QStringLiteral("0=Parametric, 1=Mask or Shape Layer"));
        generator.addProperty(pathSourceProperty);
        auto pathSourceLayer = property(
            QStringLiteral("path.sourceLayerId"),
            ArtifactCore::PropertyType::ObjectReference,
            impl_->pathSourceLayerId,
            -249);
        ArtifactCore::PropertyMetadata sourceMetadata;
        sourceMetadata.referenceTypeName = QStringLiteral("LayerID");
        pathSourceLayer->setMetadata(sourceMetadata);
        generator.addProperty(pathSourceLayer);
        generator.addProperty(property(QStringLiteral("path.profile"), ArtifactCore::PropertyType::Integer, static_cast<int>(impl_->pathTube.profile), -249));
        generator.addProperty(property(QStringLiteral("path.samples"), ArtifactCore::PropertyType::Integer, impl_->pathTube.pathSamples, -248));
        generator.addProperty(property(QStringLiteral("path.sides"), ArtifactCore::PropertyType::Integer, impl_->pathTube.sides, -247));
        generator.addProperty(property(QStringLiteral("path.radius"), ArtifactCore::PropertyType::Float, impl_->pathTube.radius, -246));
        generator.addProperty(property(QStringLiteral("path.taperStart"), ArtifactCore::PropertyType::Float, impl_->pathTube.taperStart, -245));
        generator.addProperty(property(QStringLiteral("path.taperEnd"), ArtifactCore::PropertyType::Float, impl_->pathTube.taperEnd, -244));
        generator.addProperty(property(QStringLiteral("path.twist"), ArtifactCore::PropertyType::Float, impl_->pathTube.twist, -243));
        generator.addProperty(property(QStringLiteral("path.pathOffset"), ArtifactCore::PropertyType::Float, impl_->pathTube.pathOffset, -242));
        generator.addProperty(property(QStringLiteral("path.repeatCount"), ArtifactCore::PropertyType::Float, impl_->pathTube.repeatCount, -241));
        auto trimStartProperty = property(QStringLiteral("path.trimStart"), ArtifactCore::PropertyType::Float, impl_->pathTube.trimStart, -238);
        trimStartProperty->setTooltip(QStringLiteral("Stroke trim start (0-1 of the path)"));
        generator.addProperty(trimStartProperty);
        auto trimEndProperty = property(QStringLiteral("path.trimEnd"), ArtifactCore::PropertyType::Float, impl_->pathTube.trimEnd, -237);
        trimEndProperty->setTooltip(QStringLiteral("Stroke trim end (0-1 of the path)"));
        generator.addProperty(trimEndProperty);
        generator.addProperty(property(QStringLiteral("path.pathScale"), ArtifactCore::PropertyType::Float, impl_->pathTube.pathScale, -240));
        generator.addProperty(property(QStringLiteral("path.seed"), ArtifactCore::PropertyType::Integer, static_cast<int>(impl_->pathTube.seed), -239));
    }
    groups.push_back(generator);

    ArtifactCore::PropertyGroup displacement(QStringLiteral("Displacement"));
    if (impl_->kind == Procedural3DLayerKind::Terrain) {
        displacement.addProperty(property(QStringLiteral("terrain.noiseScale"), ArtifactCore::PropertyType::Float, impl_->terrain.noiseScale, -230));
        displacement.addProperty(property(QStringLiteral("terrain.noiseAmplitude"), ArtifactCore::PropertyType::Float, impl_->terrain.noiseAmplitude, -229));
        displacement.addProperty(property(QStringLiteral("terrain.noiseOctaves"), ArtifactCore::PropertyType::Integer, impl_->terrain.noiseOctaves, -228));
        displacement.addProperty(property(QStringLiteral("terrain.noiseEvolution"), ArtifactCore::PropertyType::Float, impl_->terrain.noiseEvolution, -227));
        groups.push_back(displacement);
    } else if (impl_->kind == Procedural3DLayerKind::PathTube) {
        displacement.addProperty(property(QStringLiteral("path.noiseScale"), ArtifactCore::PropertyType::Float, impl_->pathTube.noiseScale, -230));
        displacement.addProperty(property(QStringLiteral("path.noiseAmplitude"), ArtifactCore::PropertyType::Float, impl_->pathTube.noiseAmplitude, -229));
        groups.push_back(displacement);
    }
    // TextExtrude has no noise/displacement parameters.
    // (Deform group below applies to every kind.)

    ArtifactCore::PropertyGroup deformGroup(QStringLiteral("Deform"));
    auto deformTypeProperty = property(QStringLiteral("deform.type"), ArtifactCore::PropertyType::Integer,
                                       impl_->deform.type, -225);
    deformTypeProperty->setTooltip(QStringLiteral("0=None, 1=Bend, 2=Twist, 3=Taper, 4=Displace, 5=Wave, 6=Bulge, 7=Spherify, 8=Shear, 9=Pucker, 10=Stretch, 11=Noise, 12=Smooth"));
    deformGroup.addProperty(deformTypeProperty);
    deformGroup.addProperty(property(QStringLiteral("deform.centerX"), ArtifactCore::PropertyType::Float, impl_->deform.centerX, -224));
    deformGroup.addProperty(property(QStringLiteral("deform.centerY"), ArtifactCore::PropertyType::Float, impl_->deform.centerY, -224));
    deformGroup.addProperty(property(QStringLiteral("deform.centerZ"), ArtifactCore::PropertyType::Float, impl_->deform.centerZ, -224));
    auto axisAProperty = property(QStringLiteral("deform.axisA"), ArtifactCore::PropertyType::Integer, impl_->deform.axisA, -223);
    axisAProperty->setTooltip(QStringLiteral("0=X, 1=Y, 2=Z. Bend/Twist/Taper/Stretch axis, Shear offset axis"));
    deformGroup.addProperty(axisAProperty);
    auto axisBProperty = property(QStringLiteral("deform.axisB"), ArtifactCore::PropertyType::Integer, impl_->deform.axisB, -222);
    axisBProperty->setTooltip(QStringLiteral("Shear driver axis (0=X, 1=Y, 2=Z)"));
    deformGroup.addProperty(axisBProperty);
    auto amountProperty = property(QStringLiteral("deform.amount"), ArtifactCore::PropertyType::Float, impl_->deform.amount, -221);
    amountProperty->setTooltip(QStringLiteral("Taper/Stretch factor, Displace/Noise/Wave amplitude, Bulge/Pucker/Spherify amount"));
    deformGroup.addProperty(amountProperty);
    auto angleProperty = property(QStringLiteral("deform.angle"), ArtifactCore::PropertyType::Float, impl_->deform.angle, -220);
    angleProperty->setTooltip(QStringLiteral("Bend curvature and Twist angle, radians per unit length"));
    deformGroup.addProperty(angleProperty);
    deformGroup.addProperty(property(QStringLiteral("deform.frequency"), ArtifactCore::PropertyType::Float, impl_->deform.frequency, -219));
    deformGroup.addProperty(property(QStringLiteral("deform.octaves"), ArtifactCore::PropertyType::Integer, impl_->deform.octaves, -218));
    deformGroup.addProperty(property(QStringLiteral("deform.seed"), ArtifactCore::PropertyType::Integer, impl_->deform.seed, -217));
    auto radiusProperty = property(QStringLiteral("deform.radius"), ArtifactCore::PropertyType::Float, impl_->deform.radius, -216);
    radiusProperty->setTooltip(QStringLiteral("Bulge/Spherify/Pucker falloff radius, 0 = whole mesh"));
    deformGroup.addProperty(radiusProperty);
    deformGroup.addProperty(property(QStringLiteral("deform.dirX"), ArtifactCore::PropertyType::Float, impl_->deform.dirX, -215));
    deformGroup.addProperty(property(QStringLiteral("deform.dirY"), ArtifactCore::PropertyType::Float, impl_->deform.dirY, -215));
    deformGroup.addProperty(property(QStringLiteral("deform.dirZ"), ArtifactCore::PropertyType::Float, impl_->deform.dirZ, -215));
    deformGroup.addProperty(property(QStringLiteral("deform.strength"), ArtifactCore::PropertyType::Float, impl_->deform.strength, -214));
    deformGroup.addProperty(property(QStringLiteral("deform.iterations"), ArtifactCore::PropertyType::Integer, impl_->deform.iterations, -213));
    deformGroup.addProperty(property(QStringLiteral("deform.speed"), ArtifactCore::PropertyType::Float, impl_->deform.speed, -212));
    deformGroup.addProperty(property(QStringLiteral("deform.subdivLevels"), ArtifactCore::PropertyType::Integer, impl_->deform.subdivLevels, -211));
    groups.push_back(deformGroup);

    ArtifactCore::PropertyGroup material(QStringLiteral("Material"));
    material.addProperty(property(QStringLiteral("procedural.baseColor"), ArtifactCore::PropertyType::Color, impl_->baseColor, -210));
    auto emissionColor = property(
        QStringLiteral("material.emission.color"),
        ArtifactCore::PropertyType::Color,
        impl_->material.emissionColor(),
        -209);
    emissionColor->setDisplayLabel(QStringLiteral("Emission Color"));
    material.addProperty(emissionColor);
    auto emissionStrength = property(
        QStringLiteral("material.emissionStrength"),
        ArtifactCore::PropertyType::Float,
        impl_->material.emissionStrength(),
        -208);
    emissionStrength->setDisplayLabel(QStringLiteral("Emission Strength"));
    emissionStrength->setTooltip(QStringLiteral("HDR emission intensity sent to the bloom pass."));
    material.addProperty(emissionStrength);
    auto shadingProperty = property(
        QStringLiteral("procedural.shading"),
        ArtifactCore::PropertyType::Integer,
        static_cast<int>(impl_->shading),
        -207);
    shadingProperty->setTooltip(
        QStringLiteral("0=Wire, 1=Solid, 2=Normal, 3=Lit"));
    material.addProperty(shadingProperty);
    material.addProperty(property(
        QStringLiteral("procedural.wireThickness"),
        ArtifactCore::PropertyType::Float,
        impl_->wireThickness,
        -206));
    material.addProperty(property(QStringLiteral("procedural.quality"), ArtifactCore::PropertyType::Integer,
                                  static_cast<int>(impl_->kind == Procedural3DLayerKind::Terrain
                                                       ? impl_->terrain.quality
                                                       : (impl_->kind == Procedural3DLayerKind::TextExtrude
                                                              ? impl_->textExtrude.quality
                                                              : impl_->pathTube.quality)),
                                  -205));
    groups.push_back(material);
    return groups;
}

bool ArtifactProcedural3DLayer::setLayerPropertyValue(const QString& path, const QVariant& value)
{
    auto commitChange = [this]() {
        impl_->invalidate();
        setDirty();
        Q_EMIT changed();
        return true;
    };
    const auto safeValue = [](const QVariant& input, const float fallback,
                              const float minimum, const float maximum) {
        const float raw = static_cast<float>(input.toDouble());
        return std::isfinite(raw) ? std::clamp(raw, minimum, maximum) : fallback;
    };
    const auto clearFontIdentitySnapshot = [this]() {
        impl_->textFontFingerprints.clear();
        impl_->expectedTextFontFingerprints.clear();
        impl_->textExtrudeDiagnostics = {};
        impl_->compareTextFontFingerprints = false;
        impl_->textFontIdentityChanged = false;
        impl_->textFontIdentityUnverified = false;
    };
    if (path == QStringLiteral("procedural.kind")) {
        impl_->kind = static_cast<Procedural3DLayerKind>(std::clamp(value.toInt(), 0, 2));
        return commitChange();
    }
    if (path == QStringLiteral("procedural.baseColor")) {
        const QColor color = value.value<QColor>();
        if (color.isValid()) impl_->baseColor = color;
        return commitChange();
    }
    if (path == QStringLiteral("material.emission.color")) {
        const QColor color = value.value<QColor>();
        if (color.isValid()) impl_->material.setEmissionColor(color);
        return commitChange();
    }
    if (path == QStringLiteral("material.emissionStrength")) {
        impl_->material.setEmissionStrength(
            safeValue(value, 0.0f, 0.0f, 1000000.0f));
        return commitChange();
    }
    if (path == QStringLiteral("procedural.shading")) {
        impl_->shading = static_cast<ArtifactCore::Procedural3DShading>(std::clamp(value.toInt(), 0, 3));
        return commitChange();
    }
    if (path == QStringLiteral("procedural.quality")) {
        const auto quality = static_cast<ArtifactCore::Procedural3DQuality>(std::clamp(value.toInt(), 0, 2));
        impl_->terrain.quality = quality;
        impl_->pathTube.quality = quality;
        impl_->textExtrude.quality = quality;
        return commitChange();
    }
    if (path == QStringLiteral("terrain.columns")) { impl_->terrain.columns = std::clamp(value.toInt(), 2, 4096); return commitChange(); }
    if (path == QStringLiteral("terrain.rows")) { impl_->terrain.rows = std::clamp(value.toInt(), 2, 4096); return commitChange(); }
    if (path == QStringLiteral("terrain.sizeX")) { impl_->terrain.sizeX = safeValue(value, 1.0f, 0.001f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("terrain.sizeY")) { impl_->terrain.sizeY = safeValue(value, 1.0f, 0.001f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("terrain.height")) { impl_->terrain.height = safeValue(value, 0.0f, 0.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("terrain.seed")) { impl_->terrain.seed = static_cast<std::uint32_t>(std::max(0, value.toInt())); return commitChange(); }
    if (path == QStringLiteral("terrain.heightSource")) {
        impl_->terrain.heightSource = static_cast<ArtifactCore::TerrainHeightSource>(
            std::clamp(value.toInt(), 0, 2));
        impl_->loadedTerrainHeightSourcePath.clear();
        impl_->refreshTerrainHeightSource();
        return commitChange();
    }
    if (path == QStringLiteral("terrain.heightSourcePath")) {
        impl_->terrainHeightSourcePath = value.toString().trimmed().left(32768);
        if (!impl_->terrainHeightSourcePath.isEmpty()) {
            impl_->terrain.heightSource =
                ArtifactCore::TerrainHeightSource::ImageLuminance;
        }
        impl_->loadedTerrainHeightSourcePath.clear();
        impl_->refreshTerrainHeightSource();
        return commitChange();
    }
    if (path == QStringLiteral("terrain.textureSourcePath")) {
        impl_->terrainTextureSourcePath = value.toString().trimmed().left(32768);
        return commitChange();
    }
    if (path == QStringLiteral("procedural.wireThickness")) {
        impl_->wireThickness =
            safeValue(value, 1.0f, 0.1f, 100000.0f);
        return commitChange();
    }
    if (path == QStringLiteral("terrain.audioGain")) {
        impl_->terrainAudioGain =
            safeValue(value, 1.0f, 0.0f, 1000000.0f);
        return commitChange();
    }
    if (path == QStringLiteral("terrain.uvMode")) {
        impl_->terrain.uvMode = static_cast<ArtifactCore::TerrainUvMode>(
            std::clamp(value.toInt(), 0, 2));
        return commitChange();
    }
    if (path == QStringLiteral("terrain.noiseScale")) { impl_->terrain.noiseScale = safeValue(value, 1.0f, 0.0001f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("terrain.noiseAmplitude")) { impl_->terrain.noiseAmplitude = safeValue(value, 0.0f, 0.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("terrain.noiseOctaves")) { impl_->terrain.noiseOctaves = std::clamp(value.toInt(), 1, 12); return commitChange(); }
    if (path == QStringLiteral("terrain.noiseEvolution")) { impl_->terrain.noiseEvolution = safeValue(value, 0.0f, -100000.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("path.profile")) { impl_->pathTube.profile = static_cast<ArtifactCore::ProceduralPathProfile>(std::clamp(value.toInt(), 0, 1)); return commitChange(); }
    if (path == QStringLiteral("path.source")) {
        impl_->pathTube.pathSource = static_cast<ArtifactCore::ProceduralPathSource>(
            std::clamp(value.toInt(), 0, 1));
        impl_->pathTube.pathPoints.clear();
        return commitChange();
    }
    if (path == QStringLiteral("path.sourceLayerId")) {
        impl_->pathSourceLayerId = value.toString().trimmed().left(1024);
        impl_->pathTube.pathPoints.clear();
        return commitChange();
    }
    if (path == QStringLiteral("path.samples")) { impl_->pathTube.pathSamples = std::clamp(value.toInt(), 2, 10000); return commitChange(); }
    if (path == QStringLiteral("path.sides")) { impl_->pathTube.sides = std::clamp(value.toInt(), 3, 256); return commitChange(); }
    if (path == QStringLiteral("path.radius")) { impl_->pathTube.radius = safeValue(value, 1.0f, 0.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("path.taperStart")) { impl_->pathTube.taperStart = safeValue(value, 1.0f, 0.0f, 1000.0f); return commitChange(); }
    if (path == QStringLiteral("path.taperEnd")) { impl_->pathTube.taperEnd = safeValue(value, 1.0f, 0.0f, 1000.0f); return commitChange(); }
    if (path == QStringLiteral("path.twist")) { impl_->pathTube.twist = safeValue(value, 0.0f, -100000.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("path.pathOffset")) { impl_->pathTube.pathOffset = safeValue(value, 0.0f, -100000.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("path.repeatCount")) { impl_->pathTube.repeatCount = safeValue(value, 1.0f, 0.001f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("path.trimStart")) { impl_->pathTube.trimStart = safeValue(value, 0.0f, 0.0f, 1.0f); return commitChange(); }
    if (path == QStringLiteral("path.trimEnd")) { impl_->pathTube.trimEnd = safeValue(value, 1.0f, 0.0f, 1.0f); return commitChange(); }
    if (path == QStringLiteral("path.pathScale")) { impl_->pathTube.pathScale = safeValue(value, 1.0f, 0.001f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("path.seed")) { impl_->pathTube.seed = static_cast<std::uint32_t>(std::max(0, value.toInt())); return commitChange(); }
    if (path == QStringLiteral("path.noiseScale")) { impl_->pathTube.noiseScale = safeValue(value, 1.0f, 0.0001f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("path.noiseAmplitude")) { impl_->pathTube.noiseAmplitude = safeValue(value, 0.0f, 0.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("text.value")) { clearFontIdentitySnapshot(); impl_->textExtrude.text = value.toString().left(65536); return commitChange(); }
    if (path == QStringLiteral("text.fontFamily")) { clearFontIdentitySnapshot(); impl_->textExtrude.fontFamily = value.toString().trimmed().left(256); return commitChange(); }
    if (path == QStringLiteral("text.fontSize")) { clearFontIdentitySnapshot(); impl_->textExtrude.fontSize = std::clamp(value.toInt(), 1, 1000); return commitChange(); }
    if (path == QStringLiteral("text.bold")) { clearFontIdentitySnapshot(); impl_->textExtrude.bold = value.toBool(); return commitChange(); }
    if (path == QStringLiteral("text.italic")) { clearFontIdentitySnapshot(); impl_->textExtrude.italic = value.toBool(); return commitChange(); }
    if (path == QStringLiteral("text.letterSpacing")) { impl_->textExtrude.letterSpacing = safeValue(value, 0.0f, -1000.0f, 1000.0f); return commitChange(); }
    if (path == QStringLiteral("text.lineSpacing")) { impl_->textExtrude.lineSpacing = safeValue(value, 1.0f, 0.25f, 4.0f); return commitChange(); }
    if (path == QStringLiteral("text.alignment")) {
        impl_->textExtrude.alignment = static_cast<ArtifactCore::TextExtrudeAlignment>(
            std::clamp(value.toInt(), 0, 2));
        return commitChange();
    }
    if (path == QStringLiteral("text.maxGlyphCount")) {
        impl_->textExtrude.maxGlyphCount = static_cast<std::uint32_t>(
            std::clamp(value.toInt(), 1, 16384));
        return commitChange();
    }
    if (path == QStringLiteral("text.depth")) { impl_->textExtrude.depth = safeValue(value, 40.0f, 0.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("text.bevelWidth")) { impl_->textExtrude.bevelWidth = safeValue(value, 4.0f, 0.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("text.bevelSegments")) { impl_->textExtrude.bevelSegments = std::clamp(value.toInt(), 1, 8); return commitChange(); }
    if (path == QStringLiteral("deform.type")) { impl_->deform.type = std::clamp(value.toInt(), 0, 12); return commitChange(); }
    if (path == QStringLiteral("deform.centerX")) { impl_->deform.centerX = safeValue(value, 0.0f, -100000.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("deform.centerY")) { impl_->deform.centerY = safeValue(value, 0.0f, -100000.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("deform.centerZ")) { impl_->deform.centerZ = safeValue(value, 0.0f, -100000.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("deform.axisA")) { impl_->deform.axisA = std::clamp(value.toInt(), 0, 2); return commitChange(); }
    if (path == QStringLiteral("deform.axisB")) { impl_->deform.axisB = std::clamp(value.toInt(), 0, 2); return commitChange(); }
    if (path == QStringLiteral("deform.amount")) { impl_->deform.amount = safeValue(value, 0.0f, -100000.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("deform.angle")) { impl_->deform.angle = safeValue(value, 0.0f, -100000.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("deform.frequency")) { impl_->deform.frequency = safeValue(value, 0.25f, 0.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("deform.octaves")) { impl_->deform.octaves = std::clamp(value.toInt(), 1, 8); return commitChange(); }
    if (path == QStringLiteral("deform.seed")) { impl_->deform.seed = std::max(0, value.toInt()); return commitChange(); }
    if (path == QStringLiteral("deform.radius")) { impl_->deform.radius = safeValue(value, 0.0f, 0.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("deform.dirX")) { impl_->deform.dirX = safeValue(value, 0.0f, -100000.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("deform.dirY")) { impl_->deform.dirY = safeValue(value, 1.0f, -100000.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("deform.dirZ")) { impl_->deform.dirZ = safeValue(value, 0.0f, -100000.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("deform.strength")) { impl_->deform.strength = safeValue(value, 0.5f, 0.0f, 1.0f); return commitChange(); }
    if (path == QStringLiteral("deform.iterations")) { impl_->deform.iterations = std::clamp(value.toInt(), 1, 100); return commitChange(); }
    if (path == QStringLiteral("deform.speed")) { impl_->deform.speed = safeValue(value, 1.0f, -100000.0f, 100000.0f); return commitChange(); }
    if (path == QStringLiteral("deform.subdivLevels")) { impl_->deform.subdivLevels = std::clamp(value.toInt(), 0, 3); return commitChange(); }
    return ArtifactAbstractLayer::setLayerPropertyValue(path, value);
}

ArtifactCore::SharedPtr<ArtifactProcedural3DLayer> createTerrainLayer()
{
    return ArtifactCore::makeShared<ArtifactProcedural3DLayer>(Procedural3DLayerKind::Terrain);
}

ArtifactCore::SharedPtr<ArtifactProcedural3DLayer> createPathTubeLayer()
{
    return ArtifactCore::makeShared<ArtifactProcedural3DLayer>(Procedural3DLayerKind::PathTube);
}

ArtifactCore::SharedPtr<ArtifactProcedural3DLayer> createTextExtrudeLayer()
{
    return ArtifactCore::makeShared<ArtifactProcedural3DLayer>(Procedural3DLayerKind::TextExtrude);
}

} // namespace Artifact
