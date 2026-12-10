module;
#include <string>
#include <vector>
#include <chrono>
#include <sstream>
#include <algorithm>
#include <limits>
#include <QProcessEnvironment>
#include <QString>
#include <QVariant>
#include <QVector>
#include <QChar>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonValue>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QUuid>
#include <QStringList>
module Artifact.PythonAPI;

import Script.Python.Engine;
import Artifact.Service.Project;
import Artifact.Service.Playback;
import Artifact.Project.Manager;
import Artifact.Project.Items;
import Artifact.Layer.InitParams;
import Artifact.Layer.Abstract;
import Artifact.Layers.FixedGeometry3D;
import Artifact.Service.Effect;
import Artifact.AI.WorkspaceAutomationQueueAccess;
import Artifact.Layers.Selection.Manager;
import Artifact.Composition.Abstract;
import Utils.Id;
import Artifact.Effect.Abstract;
import Artifact.Project.Settings;
import Property.Group;
import Property.Abstract;
import Frame.Position;
import Frame.Range;

namespace Artifact {

namespace {
ArtifactPlaybackService* playbackService()
{
    return ArtifactPlaybackService::instance();
}

bool toBool(const std::string& value)
{
    const QString v = QString::fromStdString(value).trimmed().toLower();
    return v == QStringLiteral("1") || v == QStringLiteral("true") || v == QStringLiteral("yes") ||
           v == QStringLiteral("on");
}

int toInt(const std::string& value, int fallback)
{
    bool ok = false;
    const int parsed = QString::fromStdString(value).trimmed().toInt(&ok);
    return ok ? parsed : fallback;
}

double toDouble(const std::string& value, double fallback)
{
    bool ok = false;
    const double parsed = QString::fromStdString(value).trimmed().toDouble(&ok);
    return ok ? parsed : fallback;
}

QString toQString(const std::string& value)
{
    return QString::fromStdString(value);
}

FootageItem* findFootageItemById(ArtifactProjectService* service,
                                 const QString& source)
{
    if (!service || source.isEmpty()) return nullptr;
    const auto project = service->getCurrentProjectSharedPtr();
    if (!project) return nullptr;

    const QUuid assetId = QUuid::fromString(source);
    const auto findInTree = [&](auto&& self, ProjectItem* item) -> FootageItem* {
        if (!item) return nullptr;
        if (item->type() == eProjectItemType::Footage) {
            auto* footage = static_cast<FootageItem*>(item);
            if ((!assetId.isNull() && footage->assetId == assetId) ||
                footage->id.toString().compare(source, Qt::CaseInsensitive) == 0) {
                return footage;
            }
        }
        for (auto* child : item->children) {
            if (auto* found = self(self, child)) return found;
        }
        return nullptr;
    };

    for (auto* root : project->projectItems()) {
        if (auto* found = findInTree(findInTree, root)) return found;
    }
    return nullptr;
}

QString resolveMediaSourcePath(ArtifactProjectService* service,
                               const QString& source,
                               FootageItem** resolvedAsset = nullptr)
{
    if (resolvedAsset) *resolvedAsset = nullptr;
    if (source.isEmpty()) return {};

    const QFileInfo directPath(source);
    if (directPath.isFile()) return directPath.absoluteFilePath();

    auto* asset = findFootageItemById(service, source);
    if (!asset) return {};
    if (resolvedAsset) *resolvedAsset = asset;
    if (!asset->filePath.isEmpty()) {
        return QFileInfo(asset->filePath).absoluteFilePath();
    }
    return asset->sequencePaths.isEmpty()
               ? QString()
               : QFileInfo(asset->sequencePaths.front()).absoluteFilePath();
}

void registerPublicApiWrappers(ArtifactCore::PythonEngine& python)
{
    const QString sourceWrapperPath =
        QDir(QFileInfo(QString::fromUtf8(__FILE__)).absolutePath())
            .filePath(QStringLiteral("artifact_api.py"));
    const QString deployedWrapperPath =
        QDir(QCoreApplication::applicationDirPath())
            .filePath(QStringLiteral("scripts/internal/artifact_api.py"));

    const QStringList wrapperPaths{sourceWrapperPath, deployedWrapperPath};
    for (const QString& wrapperPath : wrapperPaths) {
        if (!QFileInfo::exists(wrapperPath)) {
            continue;
        }
        if (python.executeFile(wrapperPath.toStdString())) {
            return;
        }
        qWarning().noquote()
            << QStringLiteral("[PythonAPI] Failed to load wrappers from %1: %2")
                   .arg(wrapperPath,
                        QString::fromStdString(python.getLastError()));
        return;
    }

    qWarning().noquote()
        << QStringLiteral("[PythonAPI] Wrapper file was not found. Checked %1 and %2")
               .arg(sourceWrapperPath, deployedWrapperPath);
}
}

void ArtifactPythonAPI::registerAll() {
    registerProjectAPI();
    registerLayerAPI();
    registerEffectAPI();
    registerRenderAPI();
    registerUtilityAPI();
    registerPublicApiWrappers(ArtifactCore::PythonEngine::instance());
}

void ArtifactPythonAPI::registerProjectAPI() {
    auto& py = ArtifactCore::PythonEngine::instance();

    py.registerFunction("_native_project_new", [](const std::vector<std::string>& args) -> std::string {
        auto* service = ArtifactProjectService::instance();
        if (!service) return "ERROR: project service unavailable";
        ArtifactProjectSettings settings;
        settings.setProjectName(args.empty() || toQString(args[0]).trimmed().isEmpty()
                                    ? QStringLiteral("Untitled")
                                    : toQString(args[0]).trimmed());
        service->createProject(settings);
        return service->hasProject() ? "OK" : "ERROR: project creation failed";
    });

    py.registerFunction("_native_project_info", [](const std::vector<std::string>&) -> std::string {
        auto* service = ArtifactProjectService::instance();
        if (!service || !service->hasProject()) return "{}";
        QJsonObject info;
        info.insert(QStringLiteral("name"), service->projectName().toQString());
        if (const auto comp = service->currentComposition().lock()) {
            const auto size = comp->settings().compositionSize();
            info.insert(QStringLiteral("width"), size.width());
            info.insert(QStringLiteral("height"), size.height());
            info.insert(QStringLiteral("fps"), comp->frameRate().framerate());
            info.insert(QStringLiteral("current_comp_id"), comp->id().toString());
        }
        return QJsonDocument(info).toJson(QJsonDocument::Compact).toStdString();
    });

    py.registerFunction("_native_current_comp_id", [](const std::vector<std::string>&) -> std::string {
        auto* service = ArtifactProjectService::instance();
        const auto comp = service ? service->currentComposition().lock()
                                  : ArtifactCompositionPtr{};
        return comp ? comp->id().toString().toStdString() : std::string();
    });

    py.registerFunction("_native_project_open", [](const std::vector<std::string>& args) -> std::string {
        if (args.empty() || toQString(args[0]).trimmed().isEmpty()) {
            return "ERROR: project path is empty";
        }
        auto& manager = ArtifactProjectManager::getInstance();
        return manager.loadFromFile(toQString(args[0]).trimmed())
                   ? "OK" : "ERROR: project load failed";
    });

    py.registerFunction("_native_project_save", [](const std::vector<std::string>& args) -> std::string {
        auto* service = ArtifactProjectService::instance();
        if (!service || !service->hasProject()) return "ERROR: no project";
        auto& manager = ArtifactProjectManager::getInstance();
        QString path = args.empty() ? manager.currentProjectPath() : toQString(args[0]).trimmed();
        if (path.isEmpty()) return "ERROR: project path is empty";
        const auto result = manager.saveToFile(path);
        return result.success ? "OK" : ("ERROR: " + result.errorMessage).toStdString();
    });

}

void ArtifactPythonAPI::registerLayerAPI() {
    auto& py = ArtifactCore::PythonEngine::instance();

    py.registerFunction("_native_get_layers", [](const std::vector<std::string>&) -> std::string {
        auto* service = ArtifactProjectService::instance();
        const auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!comp) return "[]";

        QJsonArray layers;
        for (const auto& layer : comp->allLayer()) {
            if (!layer) continue;
            QJsonObject item;
            item.insert(QStringLiteral("id"), layer->id().toString());
            item.insert(QStringLiteral("name"), layer->layerName());
            item.insert(QStringLiteral("visible"), layer->isVisible());
            item.insert(QStringLiteral("locked"), layer->isLocked());
            layers.append(item);
        }
        return QJsonDocument(layers).toJson(QJsonDocument::Compact).toStdString();
    });

    py.registerFunction("_native_get_selected_layers", [](const std::vector<std::string>&) -> std::string {
        auto* selection = ArtifactLayerSelectionManager::instance();
        if (!selection) return "[]";

        QJsonArray layers;
        for (const auto& layer : selection->selectedLayersInOrder()) {
            if (!layer) continue;
            QJsonObject item;
            item.insert(QStringLiteral("id"), layer->id().toString());
            item.insert(QStringLiteral("name"), layer->layerName());
            layers.append(item);
        }
        return QJsonDocument(layers).toJson(QJsonDocument::Compact).toStdString();
    });

    py.registerFunction("_native_create_layer", [](const std::vector<std::string>& args) -> std::string {
        auto* service = ArtifactProjectService::instance();
        if (!service || !service->hasProject()) return "ERROR: no project";
        const auto targetComposition = service->currentComposition().lock();
        if (!targetComposition) return "ERROR: no current composition";

        const QString name = args.empty() || toQString(args[0]).trimmed().isEmpty()
                                 ? QStringLiteral("Layer") : toQString(args[0]).trimmed();
        const QString type = args.size() > 1 ? toQString(args[1]).trimmed().toLower()
                                             : QStringLiteral("solid");
        const QString source = args.size() > 2 ? toQString(args[2]).trimmed()
                                               : QString();
        const QString geometry = args.size() > 3 ? toQString(args[3]).trimmed().toLower()
                                                 : QString();
        const QString compositionId = args.size() > 4
                                          ? toQString(args[4]).trimmed()
                                          : QString();
        const auto addWithParams = [&](const ArtifactLayerInitParams& params) {
            const auto layerCountBefore = targetComposition->allLayer().size();
            service->addLayerToCurrentComposition(params);
            const auto current = service->currentComposition().lock();
            return current && current->id() == targetComposition->id() &&
                   current->allLayer().size() > layerCountBefore;
        };

        if (type == QStringLiteral("solid")) {
            return addWithParams(ArtifactSolidLayerInitParams(name))
                       ? "OK" : "ERROR: layer creation failed";
        } else if (type == QStringLiteral("text")) {
            return addWithParams(ArtifactTextLayerInitParams(name))
                       ? "OK" : "ERROR: layer creation failed";
        } else if (type == QStringLiteral("null")) {
            return addWithParams(ArtifactNullLayerInitParams(name))
                       ? "OK" : "ERROR: layer creation failed";
        } else if (type == QStringLiteral("image")) {
            if (source.isEmpty()) return "ERROR: image source path or asset id is required";
            FootageItem* sourceAsset = nullptr;
            const QString sourcePath = resolveMediaSourcePath(service, source,
                                                               &sourceAsset);
            const QFileInfo sourceInfo(sourcePath);
            if (!sourceInfo.isFile()) return "ERROR: image source file not found";
            ArtifactImageInitParams params(name);
            params.setImagePath(sourceInfo.absoluteFilePath());
            if (sourceAsset && sourceAsset->isSequence &&
                sourceAsset->sequencePaths.size() > 1) {
                params.setSequencePaths(sourceAsset->sequencePaths);
                params.setSequenceFrameRate(sourceAsset->frameRate);
            }
            if (sourceAsset) {
                params.setPsdSubimageIndex(sourceAsset->subimageIndex);
                params.setInputColorSpace(sourceAsset->inputColorSpace);
                params.setInputTransferFunction(sourceAsset->inputTransferFunction);
            }
            return addWithParams(params) ? "OK" : "ERROR: image layer creation failed";
        } else if (type == QStringLiteral("shape") || type == QStringLiteral("svg")) {
            if (source.isEmpty()) return "ERROR: shape source path is required";
            const QFileInfo sourceInfo(source);
            if (!sourceInfo.isFile()) return "ERROR: shape source file not found";
            ArtifactSvgInitParams params(name);
            params.setSvgPath(sourceInfo.absoluteFilePath());
            return addWithParams(params) ? "OK" : "ERROR: shape layer creation failed";
        } else if (type == QStringLiteral("audio")) {
            if (source.isEmpty()) return "ERROR: audio source path or asset id is required";
            const QString sourcePath = resolveMediaSourcePath(service, source);
            const QFileInfo sourceInfo(sourcePath);
            if (!sourceInfo.isFile()) return "ERROR: audio source file not found";
            ArtifactAudioInitParams params(name);
            params.setAudioPath(sourceInfo.absoluteFilePath());
            return addWithParams(params) ? "OK" : "ERROR: audio layer creation failed";
        } else if (type == QStringLiteral("3d") ||
                   type == QStringLiteral("model3d") ||
                   type == QStringLiteral("3d_model")) {
            if (!geometry.isEmpty()) {
                if (!source.isEmpty()) {
                    return "ERROR: choose a 3D model path or fixed geometry";
                }
                FixedGeometry3D fixedGeometry{};
                if (geometry == QStringLiteral("plane")) {
                    fixedGeometry = FixedGeometry3D::Plane;
                } else if (geometry == QStringLiteral("box") ||
                           geometry == QStringLiteral("cube")) {
                    fixedGeometry = FixedGeometry3D::Cube;
                } else if (geometry == QStringLiteral("sphere")) {
                    fixedGeometry = FixedGeometry3D::Sphere;
                } else if (geometry == QStringLiteral("cylinder")) {
                    fixedGeometry = FixedGeometry3D::Cylinder;
                } else if (geometry == QStringLiteral("cone")) {
                    fixedGeometry = FixedGeometry3D::Cone;
                } else if (geometry == QStringLiteral("torus")) {
                    fixedGeometry = FixedGeometry3D::Torus;
                } else if (geometry == QStringLiteral("capsule")) {
                    fixedGeometry = FixedGeometry3D::Capsule;
                } else if (geometry == QStringLiteral("pyramid")) {
                    fixedGeometry = FixedGeometry3D::Pyramid;
                } else {
                    return "ERROR: unsupported 3D geometry";
                }
                return addWithParams(
                           ArtifactFixedGeometry3DLayerInitParams(name, fixedGeometry))
                           ? "OK" : "ERROR: 3D layer creation failed";
            }
            if (source.isEmpty()) {
                return "ERROR: 3D model path, asset id, or geometry is required";
            }
            const QString sourcePath = resolveMediaSourcePath(service, source);
            const QFileInfo sourceInfo(sourcePath);
            if (!sourceInfo.isFile()) return "ERROR: 3D model file not found";
            ArtifactModel3DLayerInitParams params(name);
            params.setModelPath(sourceInfo.absoluteFilePath());
            return addWithParams(params) ? "OK" : "ERROR: 3D layer creation failed";
        } else if (type == QStringLiteral("composition") ||
                   type == QStringLiteral("precomp")) {
            if (!source.isEmpty() && !compositionId.isEmpty() &&
                source != compositionId) {
                return "ERROR: choose composition_id or source";
            }
            const QString sourceId = compositionId.isEmpty() ? source : compositionId;
            if (sourceId.isEmpty()) return "ERROR: source composition id is required";
            const ArtifactCore::CompositionID sourceCompositionId(sourceId);
            if (sourceCompositionId.isNil()) {
                return "ERROR: source composition id is invalid";
            }
            const auto sourceResult = service->findComposition(sourceCompositionId);
            if (!sourceResult.success || !sourceResult.ptr.lock()) {
                return "ERROR: source composition not found";
            }
            if (!service->addCompositionLayerToCurrentComposition(sourceCompositionId)) {
                return "ERROR: composition layer creation failed or would create a cycle";
            }
            auto* selection = ArtifactLayerSelectionManager::instance();
            const auto newLayer = selection ? selection->currentLayer()
                                            : ArtifactAbstractLayerPtr{};
            if (newLayer && !service->renameLayerInCurrentComposition(newLayer->id(), name)) {
                return "ERROR: composition layer rename failed";
            }
            return "OK";
        } else {
            return "ERROR: unsupported layer type";
        }
    });

    py.registerFunction("_native_delete_layer", [](const std::vector<std::string>& args) -> std::string {
        auto* service = ArtifactProjectService::instance();
        const auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!service || !comp || args.empty()) return "ERROR: layer not found";
        for (const auto& layer : comp->allLayer()) {
            if (layer && layer->layerName().compare(toQString(args[0]), Qt::CaseInsensitive) == 0) {
                return service->removeLayerFromComposition(comp->id(), layer->id()) ? "OK"
                                                                                       : "ERROR: delete failed";
            }
        }
        return "ERROR: layer not found";
    });

    py.registerFunction("_native_duplicate_layer", [](const std::vector<std::string>& args) -> std::string {
        auto* service = ArtifactProjectService::instance();
        const auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!service || !comp || args.empty()) return "ERROR: layer not found";
        for (const auto& layer : comp->allLayer()) {
            if (layer && layer->layerName().compare(toQString(args[0]), Qt::CaseInsensitive) == 0) {
                if (!service->duplicateLayerInCurrentComposition(layer->id())) {
                    return "ERROR: duplicate failed";
                }
                if (args.size() > 1 && !toQString(args[1]).trimmed().isEmpty()) {
                    auto* selection = ArtifactLayerSelectionManager::instance();
                    const auto duplicate = selection ? selection->currentLayer() : ArtifactAbstractLayerPtr{};
                    if (!duplicate || !service->renameLayerInCurrentComposition(
                            duplicate->id(), toQString(args[1]).trimmed())) {
                        return "ERROR: duplicate rename failed";
                    }
                }
                return "OK";
            }
        }
        return "ERROR: layer not found";
    });

    py.registerFunction("_native_move_layer", [](const std::vector<std::string>& args) -> std::string {
        auto* service = ArtifactProjectService::instance();
        const auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!service || !comp || args.size() < 2) return "ERROR: invalid arguments";
        const int index = toInt(args[1], -1);
        if (index < 0) return "ERROR: invalid index";
        for (const auto& layer : comp->allLayer()) {
            if (layer && layer->layerName().compare(toQString(args[0]), Qt::CaseInsensitive) == 0) {
                return service->moveLayerInCurrentComposition(layer->id(), index) ? "OK"
                                                                                    : "ERROR: move failed";
            }
        }
        return "ERROR: layer not found";
    });

    py.registerFunction("_native_set_layer_property", [](const std::vector<std::string>& args) -> std::string {
        auto* service = ArtifactProjectService::instance();
        const auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!service || !comp || args.size() < 3) return "ERROR: invalid arguments";
        for (const auto& layer : comp->allLayer()) {
            if (!layer || layer->layerName().compare(toQString(args[0]), Qt::CaseInsensitive) != 0) continue;
            const QString property = toQString(args[1]).trimmed().toLower();
            const QString rawValue = toQString(args[2]);
            const bool value = toBool(rawValue.toStdString());
            bool ok = false;
            if (property == QStringLiteral("visible")) ok = service->setLayerVisibleInCurrentComposition(layer->id(), value);
            else if (property == QStringLiteral("locked")) ok = service->setLayerLockedInCurrentComposition(layer->id(), value);
            else if (property == QStringLiteral("solo")) ok = service->setLayerSoloInCurrentComposition(layer->id(), value);
            else if (property == QStringLiteral("shy")) ok = service->setLayerShyInCurrentComposition(layer->id(), value);
            else if (property == QStringLiteral("name")) ok = service->renameLayerInCurrentComposition(layer->id(), rawValue);
            else if (property == QStringLiteral("opacity")) {
                layer->setOpacity(static_cast<float>(toDouble(rawValue.toStdString(), 100.0)));
                ok = true;
            }
            // Dotted names are generic layer property paths (for example
            // "transform.position.x"). Numeric values are passed through as
            // double so set_layer_property is no longer restricted to bools.
            else if (property.contains('.')) {
                ok = layer->setLayerPropertyValue(property, QVariant(toDouble(rawValue.toStdString(), 0.0)));
            }
            else return "ERROR: unsupported layer property";
            return ok ? "OK" : "ERROR: property update failed";
        }
        return "ERROR: layer not found";
    });

    py.registerFunction("_native_get_layer_property", [](const std::vector<std::string>& args) -> std::string {
        auto* service = ArtifactProjectService::instance();
        const auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!service || !comp || args.size() < 2) return "null";
        for (const auto& layer : comp->allLayer()) {
            if (!layer || layer->layerName().compare(toQString(args[0]), Qt::CaseInsensitive) != 0) continue;
            const QString property = toQString(args[1]).trimmed().toLower();
            if (property == QStringLiteral("visible")) return layer->isVisible() ? "true" : "false";
            if (property == QStringLiteral("locked")) return layer->isLocked() ? "true" : "false";
            if (property == QStringLiteral("solo")) return layer->isSolo() ? "true" : "false";
            if (property == QStringLiteral("shy")) return layer->isShy() ? "true" : "false";
            if (property == QStringLiteral("name")) return QJsonDocument(QJsonObject{{QStringLiteral("value"), layer->layerName()}}).toJson(QJsonDocument::Compact).toStdString();
            if (property == QStringLiteral("opacity")) {
                QJsonObject value;
                value.insert(QStringLiteral("value"), static_cast<double>(layer->opacity()));
                return QJsonDocument(value).toJson(QJsonDocument::Compact).toStdString();
            }
            return "null";
        }
        return "null";
    });

    py.registerFunction("_native_rename_selected_layers", [](const std::vector<std::string>& args) -> std::string {
        const QString prefix = args.size() > 0 ? toQString(args[0]) : QString();
        const QString baseName = args.size() > 1 ? toQString(args[1]) : QStringLiteral("Layer");
        const QString suffix = args.size() > 2 ? toQString(args[2]) : QString();
        const int startIndex = args.size() > 3 ? std::max(1, toInt(args[3], 1)) : 1;
        const int padding = args.size() > 4 ? std::max(0, toInt(args[4], 0)) : 0;
        const bool renameSelectedOnly = args.size() > 5 ? toBool(args[5]) : true;

        auto* service = ArtifactProjectService::instance();
        auto* selection = ArtifactLayerSelectionManager::instance();
        auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!service || !selection || !comp) {
            return "ERROR: no active composition or selection";
        }

        QVector<ArtifactAbstractLayerPtr> ordered;
        const auto selected = selection->selectedLayers();
        if (selected.isEmpty()) {
            if (auto current = selection->currentLayer()) {
                ordered.push_back(current);
            }
        } else {
            ordered.reserve(selected.size());
            const auto allLayers = comp->allLayer();
            for (const auto& layer : allLayers) {
                if (layer && selected.contains(layer)) {
                    ordered.push_back(layer);
                }
            }
        }

        if (ordered.isEmpty()) {
            return "ERROR: no selected layers";
        }

        int index = startIndex;
        for (const auto& layer : ordered) {
            if (!layer) {
                continue;
            }
            if (renameSelectedOnly && layer->isLocked()) {
                continue;
            }
            const QString number = padding > 0
                                       ? QStringLiteral("%1").arg(index, padding, 10, QChar('0'))
                                       : QString::number(index);
            const QString newName =
                QStringLiteral("%1%2%3%4").arg(prefix, baseName, number, suffix);
            if (!service->renameLayerInCurrentComposition(layer->id(), newName)) {
                return std::string("ERROR: failed to rename layer ") +
                       layer->layerName().toStdString();
            }
            ++index;
        }

        return "OK";
    });

    py.registerFunction("_native_clean_selected_layers", [](const std::vector<std::string>& args) -> std::string {
        const bool clearParent = args.size() > 0 ? toBool(args[0]) : true;
        const bool clearEffects = args.size() > 1 ? toBool(args[1]) : true;
        const bool clearMarkers = args.size() > 2 ? toBool(args[2]) : true;
        const bool clearExpressions = args.size() > 3 ? toBool(args[3]) : true;
        const bool clearLabels = args.size() > 4 ? toBool(args[4]) : true;
        const bool preserveLockedLayers = args.size() > 5 ? toBool(args[5]) : true;

        auto* service = ArtifactProjectService::instance();
        auto* selection = ArtifactLayerSelectionManager::instance();
        auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!service || !selection || !comp) {
            return "ERROR: no active composition or selection";
        }

        const auto selected = selection->selectedLayers();
        QVector<ArtifactAbstractLayerPtr> ordered;
        if (selected.isEmpty()) {
            if (auto current = selection->currentLayer()) {
                ordered.push_back(current);
            }
        } else {
            const auto allLayers = comp->allLayer();
            ordered.reserve(selected.size());
            for (const auto& layer : allLayers) {
                if (layer && selected.contains(layer)) {
                    ordered.push_back(layer);
                }
            }
        }

        if (ordered.isEmpty()) {
            return "ERROR: no selected layers";
        }

        int clearedCount = 0;
        bool markersCleared = false;
        for (const auto& layer : ordered) {
            if (!layer) {
                continue;
            }
            if (preserveLockedLayers && layer->isLocked()) {
                continue;
            }

            bool changed = false;
            if (clearParent && layer->hasParent()) {
                changed |= service->clearLayerParentInCurrentComposition(layer->id());
            }

            if (clearEffects) {
                const auto effects = layer->getEffects();
                for (const auto& effect : effects) {
                    if (!effect) {
                        continue;
                    }
                    changed |= service->removeEffectFromLayerInCurrentComposition(
                        layer->id(), effect->effectID().toQString());
                }
            }

            if (clearMarkers && !markersCleared) {
                if (auto* playback = playbackService()) {
                    playback->clearAllMarkers();
                }
                markersCleared = true;
                changed = true;
            }

            if (clearExpressions) {
                for (const auto& group : layer->getLayerPropertyGroups()) {
                    for (const auto& property : group.allProperties()) {
                        if (property && property->hasExpression()) {
                            property->setExpression(QString{});
                            changed = true;
                        }
                    }
                }
                if (layer->hasScriptBinding()) {
                    layer->clearScriptBinding();
                    changed = true;
                }
            }

            if (clearLabels && layer->labelColorIndex() != 0) {
                layer->setLabelColorIndex(0);
                changed = true;
            }

            if (changed) {
                ++clearedCount;
            }
        }

        return std::string("OK: cleaned ") + std::to_string(clearedCount) + " layer(s)";
    });

    py.registerFunction("_native_trim_comp_to_content", [](const std::vector<std::string>& args) -> std::string {
        const QString trimMode = args.size() > 0 ? toQString(args[0]).trimmed() : QStringLiteral("selectedLayers");
        const int paddingFrames = args.size() > 1 ? std::max(0, toInt(args[1], 0)) : 0;
        const bool setWorkArea = args.size() > 2 ? toBool(args[2]) : true;
        const bool respectLockedLayers = args.size() > 3 ? toBool(args[3]) : true;

        auto* service = ArtifactProjectService::instance();
        auto* selection = ArtifactLayerSelectionManager::instance();
        auto comp = service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!service || !selection || !comp) {
            return "ERROR: no active composition or selection";
        }

        QVector<ArtifactAbstractLayerPtr> ordered;
        const auto selected = selection->selectedLayers();
        const auto mode = trimMode.isEmpty() ? QStringLiteral("selectedLayers") : trimMode;
        const bool useSelected = mode.compare(QStringLiteral("selectedLayers"), Qt::CaseInsensitive) == 0;
        const bool useVisible = mode.compare(QStringLiteral("visibleLayers"), Qt::CaseInsensitive) == 0;
        if (useSelected) {
            const auto allLayers = comp->allLayer();
            if (!selected.isEmpty()) {
                ordered.reserve(selected.size());
                for (const auto& layer : allLayers) {
                    if (layer && selected.contains(layer)) {
                        ordered.push_back(layer);
                    }
                }
            } else if (auto current = selection->currentLayer()) {
                ordered.push_back(current);
            }
        } else {
            const auto allLayers = comp->allLayer();
            ordered = QVector<ArtifactAbstractLayerPtr>(allLayers.begin(), allLayers.end());
        }

        if (ordered.isEmpty()) {
            return "ERROR: no layers to trim";
        }

        qint64 minIn = std::numeric_limits<qint64>::max();
        qint64 maxOut = std::numeric_limits<qint64>::min();
        for (const auto& layer : ordered) {
            if (!layer) {
                continue;
            }
            if (respectLockedLayers && layer->isLocked()) {
                continue;
            }
            if (useVisible && layer->isShy()) {
                continue;
            }
            minIn = std::min(minIn, layer->inPoint().framePosition());
            maxOut = std::max(maxOut, layer->outPoint().framePosition());
        }

        if (minIn == std::numeric_limits<qint64>::max() ||
            maxOut == std::numeric_limits<qint64>::min()) {
            return "ERROR: failed to resolve layer bounds";
        }

        const qint64 startFrame = std::max<qint64>(0, minIn - paddingFrames);
        const qint64 endFrame = std::max<qint64>(startFrame + 1, maxOut + paddingFrames);
        const FrameRange trimmedRange{FramePosition(startFrame), FramePosition(endFrame)};
        comp->setFrameRange(trimmedRange);
        if (setWorkArea) {
            if (auto *playback = ArtifactPlaybackService::instance()) {
                (void)playback->setWorkAreaRange(comp, trimmedRange);
            } else {
                comp->setWorkAreaRange(trimmedRange);
            }
        }

        return std::string("OK: trimmed to ") + std::to_string(startFrame) + "-" +
               std::to_string(endFrame);
    });

}

void ArtifactPythonAPI::registerEffectAPI() {
    auto& py = ArtifactCore::PythonEngine::instance();

    py.registerFunction("_native_available_effects", [](const std::vector<std::string>&) -> std::string {
        auto* service = ArtifactEffectService::instance();
        if (!service) return "[]";
        QJsonArray effects;
        for (const auto& info : service->availableEffects()) {
            QJsonObject item;
            item.insert(QStringLiteral("id"), info.id.toString());
            item.insert(QStringLiteral("name"), info.displayName);
            effects.append(item);
        }
        return QJsonDocument(effects).toJson(QJsonDocument::Compact).toStdString();
    });

    py.registerFunction("_native_add_effect", [](const std::vector<std::string>& args) -> std::string {
        auto* project = ArtifactProjectService::instance();
        auto* effects = ArtifactEffectService::instance();
        const auto comp = project ? project->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!project || !effects || !comp || args.size() < 2) return "ERROR: invalid arguments";
        for (const auto& layer : comp->allLayer()) {
            if (layer && layer->layerName().compare(toQString(args[0]), Qt::CaseInsensitive) == 0) {
                const auto result = effects->addEffectToLayer(layer->id(), EffectID(toQString(args[1])));
                return result.success ? "OK" : ("ERROR: " + result.message).toStdString();
            }
        }
        return "ERROR: layer not found";
    });

    py.registerFunction("_native_remove_effect", [](const std::vector<std::string>& args) -> std::string {
        auto* project = ArtifactProjectService::instance();
        auto* effects = ArtifactEffectService::instance();
        const auto comp = project ? project->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!project || !effects || !comp || args.size() < 2) return "ERROR: invalid arguments";
        for (const auto& layer : comp->allLayer()) {
            if (layer && layer->layerName().compare(toQString(args[0]), Qt::CaseInsensitive) == 0) {
                const auto result = effects->removeEffectFromLayer(layer->id(), toQString(args[1]));
                return result.success ? "OK" : ("ERROR: " + result.message).toStdString();
            }
        }
        return "ERROR: layer not found";
    });

    py.registerFunction("_native_get_effects", [](const std::vector<std::string>& args) -> std::string {
        auto* project = ArtifactProjectService::instance();
        const auto comp = project ? project->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!project || !comp || args.empty()) return "[]";
        for (const auto& layer : comp->allLayer()) {
            if (layer && layer->layerName().compare(toQString(args[0]), Qt::CaseInsensitive) == 0) {
                QJsonArray result;
                for (const auto& effect : layer->getEffects()) {
                    if (!effect) continue;
                    QJsonObject item;
                    item.insert(QStringLiteral("id"), effect->effectID().toQString());
                    item.insert(QStringLiteral("name"), effect->displayName().toQString());
                    item.insert(QStringLiteral("enabled"), effect->isEnabled());
                    result.append(item);
                }
                return QJsonDocument(result).toJson(QJsonDocument::Compact).toStdString();
            }
        }
        return "[]";
    });

    py.registerFunction("_native_set_effect_param", [](const std::vector<std::string>& args) -> std::string {
        auto* project = ArtifactProjectService::instance();
        auto* effects = ArtifactEffectService::instance();
        const auto comp = project ? project->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!project || !effects || !comp || args.size() < 4) return "ERROR: invalid arguments";
        for (const auto& layer : comp->allLayer()) {
            if (!layer || layer->layerName().compare(toQString(args[0]), Qt::CaseInsensitive) != 0) continue;
            const auto allEffects = layer->getEffects();
            const int index = toInt(args[1], -1);
            if (index < 0 || index >= static_cast<int>(allEffects.size()) || !allEffects[index]) {
                return "ERROR: effect not found";
            }
            const auto result = effects->setEffectProperty(layer->id(),
                allEffects[index]->effectID().toQString(), toQString(args[2]),
                QVariant(toQString(args[3])));
            return result.success ? "OK" : ("ERROR: " + result.message).toStdString();
        }
        return "ERROR: layer not found";
    });

    py.registerFunction("_native_get_effect_param", [](const std::vector<std::string>& args) -> std::string {
        auto* project = ArtifactProjectService::instance();
        const auto comp = project ? project->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!project || !comp || args.size() < 3) return "null";
        for (const auto& layer : comp->allLayer()) {
            if (!layer || layer->layerName().compare(toQString(args[0]), Qt::CaseInsensitive) != 0) continue;
            const int index = toInt(args[1], -1);
            const auto allEffects = layer->getEffects();
            if (index < 0 || index >= static_cast<int>(allEffects.size()) || !allEffects[index]) return "null";
            const auto property = allEffects[index]->editableProperty(toQString(args[2]));
            if (!property) return "null";
            return QJsonDocument(QJsonObject{{QStringLiteral("value"), QJsonValue::fromVariant(property->getValue())}})
                .toJson(QJsonDocument::Compact).toStdString();
        }
        return "null";
    });

}

void ArtifactPythonAPI::registerRenderAPI() {
    auto& py = ArtifactCore::PythonEngine::instance();

    py.registerFunction("_native_render", [](const std::vector<std::string>& args) -> std::string {
        auto* project = ArtifactProjectService::instance();
        auto* queue = WorkspaceAutomationQueueAccess::instance();
        const auto comp = project ? project->currentComposition().lock() : ArtifactCompositionPtr{};
        if (!project || !queue || !comp) return "ERROR: no active composition";

        const auto range = comp->frameRange();
        const int start = args.size() > 0 ? std::max(0, toInt(args[0], static_cast<int>(range.start())))
                                         : static_cast<int>(range.start());
        const int end = args.size() > 1 && !toQString(args[1]).trimmed().isEmpty()
                            ? std::max(start + 1, toInt(args[1], static_cast<int>(range.end())))
                            : static_cast<int>(range.end());
        const QString outputPath = args.size() > 2 ? toQString(args[2]).trimmed() : QString();
        const QString format = args.size() > 3 && !toQString(args[3]).trimmed().isEmpty()
                                   ? toQString(args[3]).trimmed() : QStringLiteral("png");

        queue->addRenderQueueForComposition(comp->id().toString(), comp->id().toString());
        const int index = queue->jobCount() - 1;
        if (index < 0) return "ERROR: failed to create render queue";
        queue->setJobFrameRangeAt(index, start, end);
        if (!outputPath.isEmpty()) queue->setJobOutputPathAt(index, outputPath);
        const QSize compositionSize = comp->settings().compositionSize();
        queue->setJobOutputSettingsAt(index, format, QString(),
                                      std::max(16, compositionSize.width()),
                                      std::max(16, compositionSize.height()),
                                      comp->frameRate().framerate(), 0);
        queue->startRenderQueueAt(index);
        return "OK";
    });

    py.registerFunction("_native_play", [](const std::vector<std::string>&) -> std::string {
        auto* playback = playbackService();
        if (!playback) return "ERROR: playback service unavailable";
        playback->play();
        return "OK";
    });
    py.registerFunction("_native_pause", [](const std::vector<std::string>&) -> std::string {
        auto* playback = playbackService();
        if (!playback) return "ERROR: playback service unavailable";
        playback->pause();
        return "OK";
    });
    py.registerFunction("_native_stop", [](const std::vector<std::string>&) -> std::string {
        auto* playback = playbackService();
        if (!playback) return "ERROR: playback service unavailable";
        playback->stop();
        return "OK";
    });
    py.registerFunction("_native_current_frame", [](const std::vector<std::string>&) -> std::string {
        auto* playback = playbackService();
        return playback ? std::to_string(playback->currentFrame().framePosition()) : std::string("0");
    });
    py.registerFunction("_native_set_current_frame", [](const std::vector<std::string>& args) -> std::string {
        auto* playback = playbackService();
        if (!playback || args.empty()) return "ERROR: invalid frame";
        const int frame = toInt(args[0], -1);
        if (frame < 0) return "ERROR: invalid frame";
        playback->setCurrentFrame(FramePosition(frame));
        return "OK";
    });

}

void ArtifactPythonAPI::registerUtilityAPI() {
    auto& py = ArtifactCore::PythonEngine::instance();

    py.registerFunction("_native_environment_get", [](const std::vector<std::string>& args) -> std::string {
        QJsonObject result;
        if (args.empty() || args.front().empty()) {
            result.insert(QStringLiteral("present"), false);
        } else {
            const QString name = QString::fromStdString(args.front());
            const bool present = qEnvironmentVariableIsSet(name.toUtf8().constData());
            result.insert(QStringLiteral("present"), present);
            if (present) {
                result.insert(QStringLiteral("value"), qEnvironmentVariable(name.toUtf8().constData()));
            }
        }
        return QJsonDocument(result).toJson(QJsonDocument::Compact).toStdString();
    });

    py.registerFunction("_native_environment_names", [](const std::vector<std::string>&) -> std::string {
        QJsonArray names;
        const QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        for (const QString& name : environment.keys()) {
            if (name.startsWith(QStringLiteral("ARTIFACT_"), Qt::CaseSensitive)) {
                names.append(name);
            }
        }
        return QJsonDocument(names).toJson(QJsonDocument::Compact).toStdString();
    });

}

} // namespace Artifact
