module;
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QMatrix4x4>
#include <QVector3D>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
module Artifact.Core.SmartGuidesManager;
import Memory.SharedPtr;
import Utils.Path;
import Artifact.Layer.Construction;
namespace Artifact {
namespace {
constexpr std::array<const char*, 7> snapPrioritySettingKeys{
    "snapPriority0", "snapPriority1", "snapPriority2", "snapPriority3",
    "snapPriority4", "snapPriority5", "snapPriority6"};
}
QColor GuideSettings::colorForType(GuideType type) const {
    switch (type) {
    case GuideType::LayerEdge: return layerEdgeColor;
    case GuideType::LayerCenter: return layerCenterColor;
    case GuideType::CompEdge: return compEdgeColor;
    case GuideType::CompCenter: return compCenterColor;
    case GuideType::Spacing: return spacingColor;
    case GuideType::CustomGuide: return customGuideColor;
    case GuideType::SafeArea: return safeAreaColor;
    }
    return layerEdgeColor;
}
bool GuideSettings::isTypeEnabled(GuideType type) const {
    switch (type) {
    case GuideType::LayerEdge: return layerEdgesEnabled;
    case GuideType::LayerCenter: return layerCentersEnabled;
    case GuideType::CompEdge: return compEdgesEnabled;
    case GuideType::CompCenter: return compCentersEnabled;
    case GuideType::Spacing: return spacingEnabled;
    case GuideType::CustomGuide: return customGuidesEnabled;
    case GuideType::SafeArea: return safeAreasEnabled;
    }
    return true;
}
int GuideSettings::priorityForType(GuideType type) const {
    const auto index = static_cast<std::size_t>(type);
    return index < snapPriorities.size() ? snapPriorities[index]
                                         : static_cast<int>(snapPriorities.size());
}
SmartGuidesManager* SmartGuidesManager::instance() {
    static SmartGuidesManager mgr;
    if (!mgr.settingsLoaded_) {
        mgr.loadSettings();
    }
    return &mgr;
}
const GuideSettings& SmartGuidesManager::settings() const { return settings_; }
void SmartGuidesManager::setSettings(const GuideSettings& s) {
    settings_ = s;
    if (!std::isfinite(settings_.snapSensitivity) || settings_.snapSensitivity < 0.0f) {
        settings_.snapSensitivity = 10.0f;
    }
    settings_.snapSensitivity = std::clamp(settings_.snapSensitivity, 0.0f, 50.0f);
    if (!std::isfinite(settings_.snapReleaseMultiplier)) {
        settings_.snapReleaseMultiplier = 1.6f;
    }
    settings_.snapReleaseMultiplier =
        std::clamp(settings_.snapReleaseMultiplier, 1.0f, 3.0f);
    std::array<bool, 7> seenPriorities{};
    for (const int priority : settings_.snapPriorities) {
        if (priority < 0 || priority >= static_cast<int>(seenPriorities.size()) ||
            seenPriorities[static_cast<std::size_t>(priority)]) {
            for (std::size_t index = 0; index < settings_.snapPriorities.size(); ++index) {
                settings_.snapPriorities[index] = static_cast<int>(index);
            }
            break;
        }
        seenPriorities[static_cast<std::size_t>(priority)] = true;
    }
    settingsLoaded_ = true;
}
void SmartGuidesManager::loadSettings() {
    QSettings s;
    s.beginGroup("SmartGuides");
    settings_.layerEdgesEnabled = s.value("layerEdgesEnabled", true).toBool();
    settings_.layerCentersEnabled = s.value("layerCentersEnabled", true).toBool();
    settings_.compEdgesEnabled = s.value("compEdgesEnabled", true).toBool();
    settings_.compCentersEnabled = s.value("compCentersEnabled", true).toBool();
    settings_.spacingEnabled = s.value("spacingEnabled", true).toBool();
    settings_.customGuidesEnabled = s.value("customGuidesEnabled", false).toBool();
    settings_.safeAreasEnabled = s.value("safeAreasEnabled", false).toBool();
    settings_.snapSensitivity = static_cast<float>(s.value("snapSensitivity", 10.0).toDouble());
    if (!std::isfinite(settings_.snapSensitivity) || settings_.snapSensitivity < 0.0f) {
        settings_.snapSensitivity = 10.0f;
    }
    settings_.snapSensitivity = std::clamp(settings_.snapSensitivity, 0.0f, 50.0f);
    settings_.snapReleaseMultiplier = static_cast<float>(
        s.value("snapReleaseMultiplier", 1.6).toDouble());
    if (!std::isfinite(settings_.snapReleaseMultiplier)) {
        settings_.snapReleaseMultiplier = 1.6f;
    }
    settings_.snapReleaseMultiplier =
        std::clamp(settings_.snapReleaseMultiplier, 1.0f, 3.0f);
    for (std::size_t index = 0; index < settings_.snapPriorities.size(); ++index) {
        settings_.snapPriorities[index] = s.value(
            snapPrioritySettingKeys[index], static_cast<int>(index)).toInt();
    }
    std::array<bool, 7> seenPriorities{};
    for (const int priority : settings_.snapPriorities) {
        if (priority < 0 || priority >= static_cast<int>(seenPriorities.size()) ||
            seenPriorities[static_cast<std::size_t>(priority)]) {
            for (std::size_t index = 0; index < settings_.snapPriorities.size(); ++index) {
                settings_.snapPriorities[index] = static_cast<int>(index);
            }
            break;
        }
        seenPriorities[static_cast<std::size_t>(priority)] = true;
    }
    auto readColor = [&](const char* key, const QColor& def) {
        const QVariant v = s.value(key);
        if (!v.isValid()) {
            return def;
        }
        const QColor color(v.toString());
        return color.isValid() ? color : def;
    };
    settings_.layerEdgeColor = readColor("layerEdgeColor", QColor(100, 180, 255, 180));
    settings_.layerCenterColor = readColor("layerCenterColor", QColor(100, 220, 160, 180));
    settings_.compEdgeColor = readColor("compEdgeColor", QColor(255, 200, 80, 180));
    settings_.compCenterColor = readColor("compCenterColor", QColor(255, 160, 80, 180));
    settings_.spacingColor = readColor("spacingColor", QColor(180, 140, 255, 180));
    settings_.customGuideColor = readColor("customGuideColor", QColor(255, 120, 120, 180));
    settings_.safeAreaColor = readColor("safeAreaColor", QColor(120, 255, 120, 160));
    s.endGroup();
    settingsLoaded_ = true;
}
void SmartGuidesManager::saveSettings() const {
    QSettings s;
    s.beginGroup("SmartGuides");
    s.setValue("layerEdgesEnabled", settings_.layerEdgesEnabled);
    s.setValue("layerCentersEnabled", settings_.layerCentersEnabled);
    s.setValue("compEdgesEnabled", settings_.compEdgesEnabled);
    s.setValue("compCentersEnabled", settings_.compCentersEnabled);
    s.setValue("spacingEnabled", settings_.spacingEnabled);
    s.setValue("customGuidesEnabled", settings_.customGuidesEnabled);
    s.setValue("safeAreasEnabled", settings_.safeAreasEnabled);
    s.setValue("snapSensitivity", static_cast<double>(settings_.snapSensitivity));
    s.setValue("snapReleaseMultiplier",
               static_cast<double>(settings_.snapReleaseMultiplier));
    for (std::size_t index = 0; index < settings_.snapPriorities.size(); ++index) {
        s.setValue(snapPrioritySettingKeys[index], settings_.snapPriorities[index]);
    }
    auto writeColor = [&](const char* key, const QColor& c) {
        s.setValue(key, c.name(QColor::HexArgb));
    };
    writeColor("layerEdgeColor", settings_.layerEdgeColor);
    writeColor("layerCenterColor", settings_.layerCenterColor);
    writeColor("compEdgeColor", settings_.compEdgeColor);
    writeColor("compCenterColor", settings_.compCenterColor);
    writeColor("spacingColor", settings_.spacingColor);
    writeColor("customGuideColor", settings_.customGuideColor);
    writeColor("safeAreaColor", settings_.safeAreaColor);
    s.endGroup();
}
void SmartGuidesManager::buildCustomGuides(ArtifactCompositionPtr comp, std::vector<float>& outV, std::vector<float>& outH) {
    if (!comp || !settings_.customGuidesEnabled) return;
    const auto size = comp->effectiveCompositionSize();
    if (!size.isValid()) return;
    const auto layers = comp->allLayer();
    for (const auto& layer : layers) {
        if (!layer || !layer->isVisible() || !layer->isConstructionLayer()) {
            continue;
        }
        const auto constructionLayer =
            ArtifactCore::dynamicPointerCast<ArtifactConstructionLayer>(layer);
        if (!constructionLayer) {
            continue;
        }
        const auto transform = layer->getGlobalTransform4x4();
        for (const auto& point : constructionLayer->constructionSnapPoints()) {
            const auto world = transform.map(QVector3D(float(point.x()), float(point.y()), 0));
            if (!std::isfinite(world.x()) || !std::isfinite(world.y())) continue;
            outV.push_back(world.x());
            outH.push_back(world.y());
        }
    }
}
}
