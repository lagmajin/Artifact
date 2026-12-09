module;
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numeric>
#include <utility>

#include <QJsonArray>
#include <QJsonObject>
#include <QMatrix4x4>
#include <QString>
#include <QStringList>
#include <QVector2D>
#include <QVector3D>

export module Artifact.Layer.Component.System;

import Utils.Optional;
import Container.NamedVector;
import Container.Debug;

export namespace Artifact {

enum class LayerComponentPhase : std::uint8_t {
    Source = 0,
    Drive,
    Generate,
    Arrange,
    Intent,
    Dynamics,
    Topology,
    Emit,
    RenderExtraction,
};

enum class LayerComponentScope : std::uint8_t {
    Layer = 0,
    InstanceSet,
    Composition,
};

struct LayerComponentDescriptor {
    QString componentId;
    QString typeId;
    std::uint32_t version = 1;
    bool enabled = true;
    LayerComponentPhase phase = LayerComponentPhase::Source;
    LayerComponentScope scope = LayerComponentScope::Layer;
    int order = 0;
    QStringList requiredTypeIds;
    QJsonObject settings;
};

struct LayerComponentValidationIssue {
    QString componentId;
    QString message;
    bool error = false;
};

struct LayerGeneratorDescriptor {
    QString generatorId;
    QString typeId;
    std::uint32_t version = 1;
    bool enabled = true;
    int order = 0;
    QJsonObject settings;
};

struct LayerFieldDescriptor {
    QString fieldId;
    QString typeId;
    std::uint32_t version = 1;
    bool enabled = true;
    int order = 0;
    QString blendMode = QStringLiteral("normal");
    float strength = 1.0f;
    bool invert = false;
    QJsonObject settings;
};

struct LayerModifierDescriptor {
    QString modifierId;
    QString typeId;
    std::uint32_t version = 1;
    bool enabled = true;
    int order = 0;
    QJsonObject settings;
};

inline QJsonObject toJsonObject(const LayerGeneratorDescriptor& descriptor) {
    QJsonObject obj;
    obj[QStringLiteral("generatorId")] = descriptor.generatorId;
    obj[QStringLiteral("typeId")] = descriptor.typeId;
    obj[QStringLiteral("version")] = static_cast<qint64>(descriptor.version);
    obj[QStringLiteral("enabled")] = descriptor.enabled;
    obj[QStringLiteral("order")] = descriptor.order;
    obj[QStringLiteral("settings")] = descriptor.settings;
    return obj;
}

inline ArtifactCore::Optional<LayerGeneratorDescriptor>
layerGeneratorDescriptorFromJson(const QJsonObject& obj) {
    LayerGeneratorDescriptor descriptor;
    descriptor.generatorId =
        obj.value(QStringLiteral("generatorId")).toString().trimmed();
    descriptor.typeId =
        obj.value(QStringLiteral("typeId")).toString().trimmed();
    if (descriptor.generatorId.isEmpty() || descriptor.typeId.isEmpty()) {
        return {};
    }
    descriptor.version = static_cast<std::uint32_t>(
        std::max<qint64>(1, obj.value(QStringLiteral("version")).toInteger(1)));
    descriptor.enabled = obj.value(QStringLiteral("enabled")).toBool(true);
    descriptor.order = obj.value(QStringLiteral("order")).toInt(0);
    descriptor.settings = obj.value(QStringLiteral("settings")).toObject();
    return descriptor;
}

inline QJsonObject toJsonObject(const LayerFieldDescriptor& descriptor) {
    QJsonObject obj;
    obj[QStringLiteral("fieldId")] = descriptor.fieldId;
    obj[QStringLiteral("typeId")] = descriptor.typeId;
    obj[QStringLiteral("version")] = static_cast<qint64>(descriptor.version);
    obj[QStringLiteral("enabled")] = descriptor.enabled;
    obj[QStringLiteral("order")] = descriptor.order;
    const QString blendMode = descriptor.blendMode.trimmed().isEmpty()
                                   ? QStringLiteral("normal")
                                   : descriptor.blendMode.trimmed();
    const float strength = std::isfinite(descriptor.strength)
                               ? std::clamp(descriptor.strength, 0.0f, 1.0f)
                               : 1.0f;
    obj[QStringLiteral("blendMode")] = blendMode;
    obj[QStringLiteral("strength")] = strength;
    obj[QStringLiteral("invert")] = descriptor.invert;
    obj[QStringLiteral("settings")] = descriptor.settings;
    return obj;
}

inline ArtifactCore::Optional<LayerFieldDescriptor>
layerFieldDescriptorFromJson(const QJsonObject& obj) {
    LayerFieldDescriptor descriptor;
    descriptor.fieldId =
        obj.value(QStringLiteral("fieldId")).toString().trimmed();
    descriptor.typeId =
        obj.value(QStringLiteral("typeId")).toString().trimmed();
    if (descriptor.fieldId.isEmpty() || descriptor.typeId.isEmpty()) {
        return {};
    }
    descriptor.version = static_cast<std::uint32_t>(
        std::max<qint64>(1, obj.value(QStringLiteral("version")).toInteger(1)));
    descriptor.enabled = obj.value(QStringLiteral("enabled")).toBool(true);
    descriptor.order = obj.value(QStringLiteral("order")).toInt(0);
    descriptor.blendMode = obj.value(QStringLiteral("blendMode"))
                               .toString(QStringLiteral("normal"))
                               .trimmed();
    if (descriptor.blendMode.isEmpty()) {
        descriptor.blendMode = QStringLiteral("normal");
    }
    const double strength = obj.value(QStringLiteral("strength")).toDouble(1.0);
    descriptor.strength = std::isfinite(strength)
                              ? static_cast<float>(std::clamp(strength, 0.0, 1.0))
                              : 1.0f;
    descriptor.invert = obj.value(QStringLiteral("invert")).toBool(false);
    descriptor.settings = obj.value(QStringLiteral("settings")).toObject();
    return descriptor;
}

inline QJsonObject toJsonObject(const LayerModifierDescriptor& descriptor) {
    QJsonObject obj;
    obj[QStringLiteral("modifierId")] = descriptor.modifierId;
    obj[QStringLiteral("typeId")] = descriptor.typeId;
    obj[QStringLiteral("version")] = static_cast<qint64>(descriptor.version);
    obj[QStringLiteral("enabled")] = descriptor.enabled;
    obj[QStringLiteral("order")] = descriptor.order;
    obj[QStringLiteral("settings")] = descriptor.settings;
    return obj;
}

inline ArtifactCore::Optional<LayerModifierDescriptor>
layerModifierDescriptorFromJson(const QJsonObject& obj) {
    LayerModifierDescriptor descriptor;
    descriptor.modifierId =
        obj.value(QStringLiteral("modifierId")).toString().trimmed();
    descriptor.typeId =
        obj.value(QStringLiteral("typeId")).toString().trimmed();
    if (descriptor.modifierId.isEmpty() || descriptor.typeId.isEmpty()) {
        return {};
    }
    descriptor.version = static_cast<std::uint32_t>(
        std::max<qint64>(1, obj.value(QStringLiteral("version")).toInteger(1)));
    descriptor.enabled = obj.value(QStringLiteral("enabled")).toBool(true);
    descriptor.order = obj.value(QStringLiteral("order")).toInt(0);
    descriptor.settings = obj.value(QStringLiteral("settings")).toObject();
    return descriptor;
}

struct LayerEvaluationState;

class LayerComponentHost {
public:
    bool upsert(LayerComponentDescriptor descriptor);
    bool remove(const QString& componentId);
    void clear();

    LayerComponentDescriptor* find(const QString& componentId);
    const LayerComponentDescriptor* find(const QString& componentId) const;
    LayerComponentDescriptor* findByType(const QString& typeId);
    const LayerComponentDescriptor* findByType(const QString& typeId) const;

    ArtifactCore::NamedVector<LayerComponentDescriptor> components() const;
    ArtifactCore::NamedVector<LayerComponentDescriptor> enabledForPhase(
        LayerComponentPhase phase) const;
    ArtifactCore::NamedVector<LayerComponentDescriptor> enabledForScope(
        LayerComponentScope scope) const;
    ArtifactCore::NamedVector<LayerComponentValidationIssue> validate() const;
    int autoFixValidationIssues();
    void clearTransientEventsForScope(LayerEvaluationState& state,
                                      LayerComponentScope scope) const;

    QJsonArray toJson() const;
    void fromJson(const QJsonArray& array);

private:
    ArtifactCore::NamedVector<LayerComponentDescriptor> components_{
        ArtifactCore::ContainerName{"Layer.ComponentDescriptors"}};
};

struct SimulationEntityId {
    QString ownerLayerId;
    QString componentId;
    std::uint64_t localId = 0;
    std::uint32_t generation = 0;

    bool isValid() const {
        return !ownerLayerId.trimmed().isEmpty() &&
               !componentId.trimmed().isEmpty();
    }
};

struct LayerInstanceState {
    SimulationEntityId entityId;
    QMatrix4x4 transform;
    QVector3D linearVelocity{0.0f, 0.0f, 0.0f};
    float opacity = 1.0f;
    bool active = true;
};

struct LayerMotionIntent {
    SimulationEntityId entityId;
    QVector3D desiredVelocity{0.0f, 0.0f, 0.0f};
    QVector3D desiredFacing{1.0f, 0.0f, 0.0f};
    float weight = 1.0f;
};

struct LayerContactEvent {
    SimulationEntityId first;
    SimulationEntityId second;
    QVector3D position{0.0f, 0.0f, 0.0f};
    QVector3D normal{0.0f, -1.0f, 0.0f};
    float impulse = 0.0f;
};

struct LayerFractureEvent {
    SimulationEntityId source;
    QVector3D position{0.0f, 0.0f, 0.0f};
    QVector3D impulse{0.0f, 0.0f, 0.0f};
    float damage = 0.0f;
    std::uint32_t requestedFragmentCount = 0;
};

struct LayerParticleSpawnEvent {
    SimulationEntityId source;
    QVector3D position{0.0f, 0.0f, 0.0f};
    QVector3D velocity{0.0f, 0.0f, 0.0f};
    std::uint32_t count = 0;
    std::uint32_t seed = 0;
};

struct LayerFragmentState {
    SimulationEntityId entityId;
    SimulationEntityId sourceEntityId;
    QString geometryHandle;
    QString coordinateSpace = QStringLiteral("layer-local");
    QMatrix4x4 transform;
    QVector3D linearVelocity{0.0f, 0.0f, 0.0f};
    QVector3D angularVelocity{0.0f, 0.0f, 0.0f};
    float mass = 1.0f;
    float opacity = 1.0f;
    float age = 0.0f;
    float lifetime = 1.0f;
    bool active = true;
    bool debris = false;
};

struct LayerFragmentGeometry {
    QString geometryHandle;
    QString materialHandle;
    ArtifactCore::NamedVector<QVector2D> localPolygon{
        ArtifactCore::ContainerName{"Layer.FragmentLocalPolygon"}};
    ArtifactCore::NamedVector<QVector2D> localUV{
        ArtifactCore::ContainerName{"Layer.FragmentLocalUV"}};
};

struct LayerEvaluationState {
    ArtifactCore::NamedVector<LayerInstanceState> instances{
        ArtifactCore::ContainerName{"Layer.EvaluationInstances"}};
    ArtifactCore::NamedVector<LayerFragmentState> fragments{
        ArtifactCore::ContainerName{"Layer.EvaluationFragments"}};
    ArtifactCore::NamedVector<LayerFragmentGeometry> fragmentGeometry{
        ArtifactCore::ContainerName{"Layer.EvaluationFragmentGeometry"}};
    ArtifactCore::NamedVector<LayerMotionIntent> intents{
        ArtifactCore::ContainerName{"Layer.EvaluationIntents"}};
    ArtifactCore::NamedVector<LayerContactEvent> contacts{
        ArtifactCore::ContainerName{"Layer.EvaluationContacts"}};
    ArtifactCore::NamedVector<LayerFractureEvent> pendingFractures{
        ArtifactCore::ContainerName{"Layer.PendingFractures"}};
    ArtifactCore::NamedVector<LayerParticleSpawnEvent> pendingParticleSpawns{
        ArtifactCore::ContainerName{"Layer.PendingParticleSpawns"}};

    void clearTransientEvents() {
        contacts.clear();
        pendingFractures.clear();
        pendingParticleSpawns.clear();
    }
};

struct LayerEvaluationContext {
    std::int64_t frame = 0;
    double timeSeconds = 0.0;
    float fixedDeltaSeconds = 1.0f / 60.0f;
    std::uint32_t deterministicSeed = 0;
    bool interactive = false;
};

inline QString layerComponentPhaseName(LayerComponentPhase phase) {
    switch (phase) {
    case LayerComponentPhase::Source:
        return QStringLiteral("source");
    case LayerComponentPhase::Drive:
        return QStringLiteral("drive");
    case LayerComponentPhase::Generate:
        return QStringLiteral("generate");
    case LayerComponentPhase::Arrange:
        return QStringLiteral("arrange");
    case LayerComponentPhase::Intent:
        return QStringLiteral("intent");
    case LayerComponentPhase::Dynamics:
        return QStringLiteral("dynamics");
    case LayerComponentPhase::Topology:
        return QStringLiteral("topology");
    case LayerComponentPhase::Emit:
        return QStringLiteral("emit");
    case LayerComponentPhase::RenderExtraction:
        return QStringLiteral("render");
    }
    return QStringLiteral("source");
}

inline ArtifactCore::Optional<LayerComponentPhase>
layerComponentPhaseFromName(const QString& name) {
    const QString normalized = name.trimmed().toLower();
    if (normalized == QStringLiteral("source"))
        return LayerComponentPhase::Source;
    if (normalized == QStringLiteral("drive"))
        return LayerComponentPhase::Drive;
    if (normalized == QStringLiteral("generate"))
        return LayerComponentPhase::Generate;
    if (normalized == QStringLiteral("arrange"))
        return LayerComponentPhase::Arrange;
    if (normalized == QStringLiteral("intent"))
        return LayerComponentPhase::Intent;
    if (normalized == QStringLiteral("dynamics"))
        return LayerComponentPhase::Dynamics;
    if (normalized == QStringLiteral("topology"))
        return LayerComponentPhase::Topology;
    if (normalized == QStringLiteral("emit"))
        return LayerComponentPhase::Emit;
    if (normalized == QStringLiteral("render"))
        return LayerComponentPhase::RenderExtraction;
    return {};
}

inline QString layerComponentScopeName(LayerComponentScope scope) {
    switch (scope) {
    case LayerComponentScope::Layer:
        return QStringLiteral("layer");
    case LayerComponentScope::InstanceSet:
        return QStringLiteral("instances");
    case LayerComponentScope::Composition:
        return QStringLiteral("composition");
    }
    return QStringLiteral("layer");
}

inline LayerComponentScope layerComponentScopeFromName(const QString& name) {
    const QString normalized = name.trimmed().toLower();
    if (normalized == QStringLiteral("instances"))
        return LayerComponentScope::InstanceSet;
    if (normalized == QStringLiteral("composition"))
        return LayerComponentScope::Composition;
    return LayerComponentScope::Layer;
}

inline bool LayerComponentHost::upsert(LayerComponentDescriptor descriptor) {
    descriptor.componentId = descriptor.componentId.trimmed();
    descriptor.typeId = descriptor.typeId.trimmed();
    if (descriptor.componentId.isEmpty() || descriptor.typeId.isEmpty()) {
        return false;
    }

    if (auto* existing = find(descriptor.componentId)) {
        *existing = std::move(descriptor);
        return true;
    }
    components_.push_back(std::move(descriptor));
    return true;
}

inline bool LayerComponentHost::remove(const QString& componentId) {
    const QString normalized = componentId.trimmed();
    const auto oldSize = components_.size();
    components_.removeIf(
        [&normalized](const LayerComponentDescriptor& descriptor) {
            return descriptor.componentId == normalized;
        });
    return components_.size() != oldSize;
}

inline void LayerComponentHost::clear() {
    components_.clear();
}

inline LayerComponentDescriptor*
LayerComponentHost::find(const QString& componentId) {
    const QString normalized = componentId.trimmed();
    for (auto& descriptor : components_) {
        if (descriptor.componentId == normalized)
            return &descriptor;
    }
    return nullptr;
}

inline const LayerComponentDescriptor*
LayerComponentHost::find(const QString& componentId) const {
    const QString normalized = componentId.trimmed();
    for (const auto& descriptor : components_) {
        if (descriptor.componentId == normalized)
            return &descriptor;
    }
    return nullptr;
}

inline LayerComponentDescriptor*
LayerComponentHost::findByType(const QString& typeId) {
    const QString normalized = typeId.trimmed();
    for (auto& descriptor : components_) {
        if (descriptor.typeId == normalized)
            return &descriptor;
    }
    return nullptr;
}

inline const LayerComponentDescriptor*
LayerComponentHost::findByType(const QString& typeId) const {
    const QString normalized = typeId.trimmed();
    for (const auto& descriptor : components_) {
        if (descriptor.typeId == normalized)
            return &descriptor;
    }
    return nullptr;
}

inline ArtifactCore::NamedVector<LayerComponentDescriptor>
LayerComponentHost::components() const {
    return components_;
}

inline ArtifactCore::NamedVector<LayerComponentDescriptor>
LayerComponentHost::enabledForPhase(LayerComponentPhase phase) const {
    ArtifactCore::NamedVector<LayerComponentDescriptor> result{
        ArtifactCore::ContainerName{"Layer.EnabledPhaseComponents"}};
    for (const auto& descriptor : components_) {
        if (descriptor.enabled && descriptor.phase == phase) {
            result.push_back(descriptor);
        }
    }
    std::stable_sort(
        result.begin(), result.end(),
        [](const LayerComponentDescriptor& a,
           const LayerComponentDescriptor& b) {
            if (a.order != b.order)
                return a.order < b.order;
            return a.componentId < b.componentId;
        });
    return result;
}

inline ArtifactCore::NamedVector<LayerComponentValidationIssue>
LayerComponentHost::validate() const {
    ArtifactCore::NamedVector<LayerComponentValidationIssue> issues{
        ArtifactCore::ContainerName{"Layer.ComponentValidationIssues"}};
    for (std::size_t i = 0; i < components_.size(); ++i) {
        const auto& descriptor = components_[i];
        const QString componentLabel = descriptor.componentId.trimmed().isEmpty()
                                           ? descriptor.typeId.trimmed()
                                           : descriptor.componentId.trimmed();
        if (descriptor.componentId.trimmed().isEmpty() ||
            descriptor.typeId.trimmed().isEmpty()) {
            issues.push_back(
                {descriptor.componentId,
                 QStringLiteral("Component id and type id must be non-empty."),
                 true});
            continue;
        }
        for (std::size_t j = i + 1; j < components_.size(); ++j) {
            if (components_[j].componentId == descriptor.componentId) {
                issues.push_back(
                    {descriptor.componentId,
                     QStringLiteral("Duplicate component id."),
                     true});
            }
        }
        for (const auto& requiredTypeId : descriptor.requiredTypeIds) {
            if (requiredTypeId.trimmed().isEmpty()) {
                issues.push_back(
                    {descriptor.componentId,
                     QStringLiteral("Required component type id must be non-empty."),
                     true});
                continue;
            }
            const auto* dependency = findByType(requiredTypeId);
            if (!dependency) {
                QString message = QStringLiteral(
                    "%1 requires %2, but that component is missing.");
                message = message.arg(componentLabel);
                message = message.arg(requiredTypeId);
                issues.push_back(
                    {descriptor.componentId,
                     message,
                     true});
            } else if (descriptor.enabled && !dependency->enabled) {
                QString message = QStringLiteral(
                    "%1 requires %2 to be enabled first.");
                message = message.arg(componentLabel);
                message = message.arg(requiredTypeId);
                issues.push_back(
                    {descriptor.componentId,
                     message,
                     true});
            } else if (static_cast<int>(dependency->phase) >
                       static_cast<int>(descriptor.phase)) {
                QString message = QStringLiteral(
                    "%1 depends on %2, but %2 evaluates later (%3 -> %4).");
                message = message.arg(componentLabel);
                message = message.arg(requiredTypeId);
                message = message.arg(
                    layerComponentPhaseName(descriptor.phase));
                message = message.arg(
                    layerComponentPhaseName(dependency->phase));
                issues.push_back(
                    {descriptor.componentId,
                     message,
                     true});
            }
        }
    }

    // Dependency cycles make phase ordering and deterministic evaluation
    // ambiguous. Detect them separately from missing/late dependencies so a
    // malformed descriptor graph cannot silently enter the evaluator.
    ArtifactCore::NamedVector<QString> visiting{
        ArtifactCore::ContainerName{"Layer.ComponentValidationVisiting"}};
    ArtifactCore::NamedVector<QString> visited{
        ArtifactCore::ContainerName{"Layer.ComponentValidationVisited"}};
    std::function<void(const QString&)> visit = [&](const QString& typeId) {
        if (std::find(visited.begin(), visited.end(), typeId) != visited.end()) {
            return;
        }
        const auto cycleBegin = std::find(visiting.begin(), visiting.end(), typeId);
        if (cycleBegin != visiting.end()) {
            const QString cycle = std::accumulate(
                cycleBegin, visiting.end(), QString(),
                [](const QString& left, const QString& right) {
                    return left.isEmpty() ? right : left + QStringLiteral(" -> ") + right;
                });
            issues.push_back({typeId,
                              QStringLiteral("Component dependency cycle: %1 -> %2")
                                  .arg(cycle)
                                  .arg(typeId),
                              true});
            return;
        }
        const auto* descriptor = findByType(typeId);
        if (!descriptor) {
            return;
        }
        visiting.push_back(typeId);
        for (const auto& requiredTypeId : descriptor->requiredTypeIds) {
            visit(requiredTypeId.trimmed());
        }
        visiting.popBack();
        visited.push_back(typeId);
    };
    for (const auto& descriptor : components_) {
        visit(descriptor.typeId.trimmed());
    }
    return issues;
}

inline int LayerComponentHost::autoFixValidationIssues() {
    int fixed = 0;
    auto issues = validate();
    if (issues.empty()) return 0;
    ArtifactCore::NamedVector<QString> toDisable{
        ArtifactCore::ContainerName{"Layer.ComponentValidationDisable"}};
    const auto queueDisable = [&toDisable](const QString& componentId) {
        if (std::find(toDisable.begin(), toDisable.end(), componentId) ==
            toDisable.end()) {
            toDisable.push_back(componentId);
        }
    };
    for (const auto& issue : issues) {
        if (issue.message.contains(QStringLiteral("Duplicate component id"))) {
            bool first = true;
            for (std::size_t index = 0; index < components_.size();) {
                const auto* descriptor = components_.at(index);
                if (descriptor && descriptor->componentId == issue.componentId) {
                    if (first) {
                        first = false;
                        ++index;
                    } else if (components_.removeAt(index)) {
                        ++fixed;
                    }
                } else {
                    ++index;
                }
            }
        } else if (issue.message.contains(QStringLiteral("requires")) && issue.message.contains(QStringLiteral("missing"))) {
            queueDisable(issue.componentId);
        } else if (issue.message.contains(QStringLiteral("dependency cycle"))) {
            QString cycleId = issue.componentId;
            if (auto* d = find(cycleId)) { d->enabled = false; ++fixed; }
        } else if (issue.message.contains(QStringLiteral("evaluates later"))) {
            queueDisable(issue.componentId);
        }
    }
    for (const auto& id : toDisable) {
        if (auto* d = find(id)) {
            if (d->enabled) { d->enabled = false; ++fixed; }
        }
    }
    return fixed;
}

inline ArtifactCore::NamedVector<LayerComponentDescriptor>
LayerComponentHost::enabledForScope(LayerComponentScope scope) const {
    ArtifactCore::NamedVector<LayerComponentDescriptor> result{
        ArtifactCore::ContainerName{"Layer.EnabledScopeComponents"}};
    for (const auto& d : components_) {
        if (d.enabled && d.scope == scope) result.push_back(d);
    }
    std::stable_sort(result.begin(), result.end(),
        [](const LayerComponentDescriptor& a, const LayerComponentDescriptor& b){
            if (a.order != b.order) return a.order < b.order;
            return a.componentId < b.componentId;
        });
    return result;
}

inline void LayerComponentHost::clearTransientEventsForScope(
    LayerEvaluationState& state, LayerComponentScope scope) const {
    if (scope == LayerComponentScope::Composition) {
        state.contacts.clear();
        state.pendingFractures.clear();
        state.pendingParticleSpawns.clear();
        return;
    }
    if (scope == LayerComponentScope::InstanceSet) {
        state.instances.clear();
        state.fragments.clear();
        state.fragmentGeometry.clear();
        state.intents.clear();
        state.contacts.clear();
        state.pendingFractures.clear();
        state.pendingParticleSpawns.clear();
        return;
    }
    state.clearTransientEvents();
}

inline QJsonArray LayerComponentHost::toJson() const {
    QJsonArray array;
    for (const auto& descriptor : components_) {
        QJsonObject obj;
        obj[QStringLiteral("componentId")] = descriptor.componentId;
        obj[QStringLiteral("typeId")] = descriptor.typeId;
        obj[QStringLiteral("version")] =
            static_cast<qint64>(descriptor.version);
        obj[QStringLiteral("enabled")] = descriptor.enabled;
        obj[QStringLiteral("phase")] =
            layerComponentPhaseName(descriptor.phase);
        obj[QStringLiteral("scope")] =
            layerComponentScopeName(descriptor.scope);
        obj[QStringLiteral("order")] = descriptor.order;
        QJsonArray dependencies;
        for (const auto& dependency : descriptor.requiredTypeIds) {
            dependencies.append(dependency);
        }
        obj[QStringLiteral("requires")] = dependencies;
        obj[QStringLiteral("settings")] = descriptor.settings;
        array.append(obj);
    }
    return array;
}

inline void LayerComponentHost::fromJson(const QJsonArray& array) {
    components_.clear();
    for (const auto& value : array) {
        if (!value.isObject())
            continue;
        const auto obj = value.toObject();
        LayerComponentDescriptor descriptor;
        descriptor.componentId =
            obj.value(QStringLiteral("componentId")).toString();
        descriptor.typeId = obj.value(QStringLiteral("typeId")).toString();
        descriptor.version = static_cast<std::uint32_t>(
            std::max<qint64>(
                1, obj.value(QStringLiteral("version")).toInteger(1)));
        descriptor.enabled =
            obj.value(QStringLiteral("enabled")).toBool(true);
        descriptor.phase =
            layerComponentPhaseFromName(
                obj.value(QStringLiteral("phase")).toString())
                .value_or(LayerComponentPhase::Source);
        descriptor.scope = layerComponentScopeFromName(
            obj.value(QStringLiteral("scope")).toString());
        descriptor.order =
            obj.value(QStringLiteral("order")).toInt(0);
        const auto dependencies =
            obj.value(QStringLiteral("requires")).toArray();
        for (const auto& dependency : dependencies) {
            const QString typeId = dependency.toString().trimmed();
            if (!typeId.isEmpty())
                descriptor.requiredTypeIds.push_back(typeId);
        }
        descriptor.settings =
            obj.value(QStringLiteral("settings")).toObject();
        upsert(std::move(descriptor));
    }
}

inline LayerComponentDescriptor makeClonerComponentDescriptor(bool enabled) {
    return {
        QStringLiteral("builtin.cloner"),
        QStringLiteral("artifact.component.cloner"),
        1,
        enabled,
        LayerComponentPhase::Generate,
        LayerComponentScope::InstanceSet,
        100,
        {},
        {},
    };
}

inline LayerComponentDescriptor makeLayoutComponentDescriptor(bool enabled) {
    return {
        QStringLiteral("builtin.layout"),
        QStringLiteral("artifact.component.layout"),
        1,
        enabled,
        LayerComponentPhase::Arrange,
        LayerComponentScope::InstanceSet,
        200,
        {QStringLiteral("artifact.component.cloner")},
        {},
    };
}

inline LayerComponentDescriptor makeCrowdComponentDescriptor(bool enabled) {
    return {
        QStringLiteral("builtin.crowd"),
        QStringLiteral("artifact.component.crowd"),
        1,
        enabled,
        LayerComponentPhase::Intent,
        LayerComponentScope::InstanceSet,
        300,
        {QStringLiteral("artifact.component.cloner")},
        {},
    };
}

inline LayerComponentDescriptor makeMotionDynamicsComponentDescriptor(
    bool enabled) {
    return {
        QStringLiteral("builtin.motion-dynamics"),
        QStringLiteral("artifact.component.motion-dynamics"),
        1,
        enabled,
        LayerComponentPhase::Drive,
        LayerComponentScope::Layer,
        400,
        {},
        {},
    };
}

inline LayerComponentDescriptor makeSequencePlayerComponentDescriptor(
    bool enabled) {
    return {
        QStringLiteral("builtin.sequence-player"),
        QStringLiteral("artifact.component.sequence-player"),
        1,
        enabled,
        LayerComponentPhase::Drive,
        LayerComponentScope::InstanceSet,
        350,
        {},
        {},
    };
}

inline LayerComponentDescriptor makeCollisionComponentDescriptor(bool enabled) {
    return {
        QStringLiteral("builtin.collision"),
        QStringLiteral("artifact.component.collision"),
        1,
        enabled,
        LayerComponentPhase::Dynamics,
        LayerComponentScope::Composition,
        500,
        {QStringLiteral("artifact.component.cloner")},
        {},
    };
}

inline LayerComponentDescriptor makeRigidBody3DComponentDescriptor(
    bool enabled) {
    return {
        QStringLiteral("builtin.rigid-body-3d"),
        QStringLiteral("artifact.component.rigid-body-3d"),
        1,
        enabled,
        LayerComponentPhase::Dynamics,
        LayerComponentScope::Composition,
        505,
        {},
        {},
    };
}

inline LayerComponentDescriptor makeJointComponentDescriptor(bool enabled) {
    return {
        QStringLiteral("builtin.joint"),
        QStringLiteral("artifact.component.joint"),
        1,
        enabled,
        LayerComponentPhase::Dynamics,
        LayerComponentScope::Composition,
        510,
        {QStringLiteral("artifact.component.collision")},
        {},
    };
}

inline LayerComponentDescriptor makeFractureComponentDescriptor(bool enabled) {
    return {
        QStringLiteral("builtin.fracture"),
        QStringLiteral("artifact.component.fracture"),
        1,
        enabled,
        LayerComponentPhase::Topology,
        LayerComponentScope::InstanceSet,
        600,
        {},
        {},
    };
}

inline LayerComponentDescriptor makeParticleEmitterComponentDescriptor(
    bool enabled) {
    return {
        QStringLiteral("builtin.particle-emitter"),
        QStringLiteral("artifact.component.particle-emitter"),
        1,
        enabled,
        LayerComponentPhase::Emit,
        LayerComponentScope::InstanceSet,
        700,
        {QStringLiteral("artifact.component.cloner")},
        {},
    };
}

inline LayerComponentDescriptor makeFluidComponentDescriptor(bool enabled) {
    return {
        QStringLiteral("builtin.fluid"),
        QStringLiteral("artifact.component.fluid"),
        1,
        enabled,
        LayerComponentPhase::Dynamics,
        LayerComponentScope::Composition,
        750,
        {},
        {},
    };
}

// Pyro is the domain-owned combustion / smoke simulation. It is scoped to
// Composition like the fluid component because a single simulation instance is
// registered per layer in PhysicsSystem, not per clip or per generated copy.
inline LayerComponentDescriptor makePyroComponentDescriptor(bool enabled) {
    return {
        QStringLiteral("builtin.pyro"),
        QStringLiteral("artifact.component.pyro"),
        1,
        enabled,
        LayerComponentPhase::Dynamics,
        LayerComponentScope::Composition,
        760,
        {},
        {},
    };
}

// Script attaches an ArtifactScript behaviour tree to the layer. It is a
// Layer-scope component: the script instance is owned by the layer itself, not
// by a composition-wide simulation like fluid / pyro. It runs in the Intent
// phase, after arrangement and before dynamics.
inline LayerComponentDescriptor makeScriptComponentDescriptor(bool enabled) {
    return {
        QStringLiteral("builtin.script"),
        QStringLiteral("artifact.component.script"),
        1,
        enabled,
        LayerComponentPhase::Intent,
        LayerComponentScope::Layer,
        800,
        {},
        {},
    };
}

} // namespace Artifact
