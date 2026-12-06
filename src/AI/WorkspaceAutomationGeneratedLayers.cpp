#include "../../include/AI/WorkspaceAutomationGeneratedLayers.hpp"
#include "../../include/AI/WorkspaceAutomationProject.hpp"
#include "../../include/AI/WorkspaceAutomationUndo.hpp"
#include <algorithm>
#include <cstdint>
#include <memory>
#include <QColor>
#include <QString>
#include <QVariant>

import Artifact.Composition.Abstract;
import Artifact.Composition.Result;
import Artifact.Layer.Abstract;
import Artifact.Layer.InitParams;
import ImageProcessing.ProceduralTexture;
import Artifact.Layers.SolidImage;
import Artifact.Layers.Noise;
import Artifact.Service.Project;
import Undo.UndoManager;
import Memory.SharedPtr;
import Utils.Id;
import Utils.String.UniString;
import Color.Float;

namespace Artifact::WorkspaceAutomationGeneratedLayers {

using namespace ArtifactCore;

QVariant createSolidLayer(const QString& compositionId, const QString& name, const QString& colorHex, int width, int height)
{
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return QVariantMap{
            {QStringLiteral("success"), false},
            {QStringLiteral("error"), QStringLiteral("ProjectService not available")}
        };
    }

    ArtifactCompositionPtr comp;
    if (compositionId.isEmpty() || compositionId == QStringLiteral("current")) {
        comp = service->currentComposition().lock();
    } else {
        auto result = service->findComposition(CompositionID(compositionId));
        if (result.success) {
            comp = result.ptr.lock();
        }
    }

    if (!comp) {
        return QVariantMap{
            {QStringLiteral("success"), false},
            {QStringLiteral("error"), QStringLiteral("Composition not found")}
        };
    }

    QColor qColor(colorHex);
    if (!qColor.isValid()) {
        qColor = Qt::white;
    }
    FloatColor color(qColor.redF(), qColor.greenF(), qColor.blueF(), qColor.alphaF());

    auto solidLayer = ArtifactCore::makeShared<ArtifactSolidImageLayer>();
    solidLayer->setLayerName(name.isEmpty() ? QStringLiteral("Solid Layer") : name);
    solidLayer->setColor(color);

    QSize compSize = comp->settings().compositionSize();
    solidLayer->setSize(width > 0 ? width : compSize.width(), height > 0 ? height : compSize.height());

    if (auto* undo = UndoManager::instance()) {
        if (!pushWorkspaceUndoCommandAndVerify(undo,
                std::make_unique<AddLayerCommand>(comp, solidLayer, true),
                [&]() { return comp->containsLayerById(solidLayer->id()); })) {
            return QVariantMap{
                {QStringLiteral("success"), false},
                {QStringLiteral("error"), QStringLiteral("Failed to add layer to composition")}
            };
        }
    } else {
        const auto result = comp->appendLayerTop(solidLayer);
        if (!result.success) {
            return QVariantMap{
                {QStringLiteral("success"), false},
                {QStringLiteral("error"), QStringLiteral("Failed to add layer to composition")}
            };
        }
    }
    if (!comp->containsLayerById(solidLayer->id())) {
        return QVariantMap{
            {QStringLiteral("success"), false},
            {QStringLiteral("error"), QStringLiteral("Failed to add layer to composition")}
        };
    }

    comp->changed();
    WorkspaceAutomationProject::publishLayerCreated(comp->id().toString(), solidLayer->id().toString());

    return QVariantMap{
        {QStringLiteral("success"), true},
        {QStringLiteral("layerId"), solidLayer->id().toString()}
    };
}

QVariant createNoiseLayer(const QString& compositionId, const QString& name, int width, int height, int seed, const QString& kind)
{
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return QVariantMap{{QStringLiteral("success"), false}, {QStringLiteral("error"), QStringLiteral("ProjectService not available")}};
    }

    ArtifactCompositionPtr comp;
    if (compositionId.isEmpty() || compositionId == QStringLiteral("current")) {
        comp = service->currentComposition().lock();
    } else {
        auto result = service->findComposition(CompositionID(compositionId));
        if (result.success) comp = result.ptr.lock();
    }
    if (!comp) {
        return QVariantMap{{QStringLiteral("success"), false}, {QStringLiteral("error"), QStringLiteral("Composition not found")}};
    }

    ArtifactNoiseLayerInitParams params(name.isEmpty() ? QStringLiteral("Noise Layer") : name);
    QSize compSize = comp->settings().compositionSize();
    params.setWidth(width > 0 ? width : compSize.width());
    params.setHeight(height > 0 ? height : compSize.height());
    params.setSeed(static_cast<std::uint32_t>(std::clamp(seed, 0, 9999)));
    const QString normalizedKind = kind.trimmed().toLower();
    if (normalizedKind == QStringLiteral("simplex")) params.setKind(ArtifactCore::ProceduralTextureGeneratorKind::Simplex);
    else if (normalizedKind == QStringLiteral("fbm")) params.setKind(ArtifactCore::ProceduralTextureGeneratorKind::FBM);
    else if (normalizedKind == QStringLiteral("voronoi")) params.setKind(ArtifactCore::ProceduralTextureGeneratorKind::Voronoi);
    else if (normalizedKind == QStringLiteral("white")) params.setKind(ArtifactCore::ProceduralTextureGeneratorKind::White);
    else if (normalizedKind == QStringLiteral("value")) params.setKind(ArtifactCore::ProceduralTextureGeneratorKind::Value);
    else if (normalizedKind == QStringLiteral("gradient")) params.setKind(ArtifactCore::ProceduralTextureGeneratorKind::Gradient);
    else if (normalizedKind == QStringLiteral("marble")) params.setPreset(ArtifactCore::ProceduralTexturePreset::Marble);
    else if (normalizedKind == QStringLiteral("clouds")) params.setPreset(ArtifactCore::ProceduralTexturePreset::Clouds);
    else if (normalizedKind == QStringLiteral("cellular")) params.setPreset(ArtifactCore::ProceduralTexturePreset::Cellular);
    else if (normalizedKind == QStringLiteral("fabric")) params.setPreset(ArtifactCore::ProceduralTexturePreset::Fabric);
    else if (normalizedKind == QStringLiteral("terrain")) params.setPreset(ArtifactCore::ProceduralTexturePreset::Terrain);
    else if (normalizedKind == QStringLiteral("metal")) params.setPreset(ArtifactCore::ProceduralTexturePreset::Metal);

    auto noiseLayer = ArtifactCore::makeShared<ArtifactNoiseLayer>();
    noiseLayer->setLayerName(params.name().toQString());
    noiseLayer->setSize(params.width(), params.height());
    auto settings = params.hasPreset()
        ? ArtifactCore::ProceduralTextureGenerator::makePreset(
              params.preset(), params.seed())
        : noiseLayer->settings();
    settings.width = params.width();
    settings.height = params.height();
    settings.primary.seed = params.seed();
    if (!params.hasPreset()) {
        settings.primary.kind = params.kind();
    }
    noiseLayer->setSettings(settings);
    if (auto* undo = UndoManager::instance()) {
        if (!pushWorkspaceUndoCommandAndVerify(undo,
                std::make_unique<AddLayerCommand>(comp, noiseLayer, true),
                [&]() { return comp->containsLayerById(noiseLayer->id()); })) {
            return QVariantMap{{QStringLiteral("success"), false},
                               {QStringLiteral("error"), QStringLiteral("Failed to add layer to composition")}};
        }
    } else {
        const auto result = comp->appendLayerTop(noiseLayer);
        if (!result.success) {
            return QVariantMap{{QStringLiteral("success"), false}, {QStringLiteral("error"), QStringLiteral("Failed to add layer to composition")}};
        }
    }
    if (!comp->containsLayerById(noiseLayer->id())) {
        return QVariantMap{{QStringLiteral("success"), false}, {QStringLiteral("error"), QStringLiteral("Failed to add layer to composition")}};
    }
    comp->changed();
    WorkspaceAutomationProject::publishLayerCreated(comp->id().toString(), noiseLayer->id().toString());
    return QVariantMap{{QStringLiteral("success"), true}, {QStringLiteral("compositionId"), comp->id().toString()}, {QStringLiteral("layerId"), noiseLayer->id().toString()}, {QStringLiteral("layerName"), noiseLayer->layerName()}};
}

} // namespace Artifact::WorkspaceAutomationGeneratedLayers
