module;
#include "WorkspaceAutomationImplementation.hpp"
#include <QList>
#include <QString>
#include <QStringView>
#include <QVariant>

export module Artifact.AI.WorkspaceAutomation;

import Core.AI.Describable;

export namespace Artifact {

class WorkspaceAutomation : public ArtifactCore::IDescribable {
public:
    static void ensureRegistered()
    {
        WorkspaceAutomationImplementation::ensureRegistered();
    }
    static WorkspaceAutomation& instance()
    {
        static WorkspaceAutomation automation;
        return automation;
    }
    static QVariant safeWriteAuditLogSnapshot()
    {
        return WorkspaceAutomationImplementation::safeWriteAuditLogSnapshot();
    }
    static QVariant saveSafeWriteAuditLog(const QString& path)
    {
        return WorkspaceAutomationImplementation::saveSafeWriteAuditLog(path);
    }
    static QVariant loadSafeWriteAuditLog(const QString& path)
    {
        return WorkspaceAutomationImplementation::loadSafeWriteAuditLog(path);
    }

    QString className() const override
    {
        return static_cast<ArtifactCore::IDescribable*>(WorkspaceAutomationImplementation::describable())->className();
    }
    ArtifactCore::LocalizedText briefDescription() const override
    {
        return static_cast<ArtifactCore::IDescribable*>(WorkspaceAutomationImplementation::describable())->briefDescription();
    }
    ArtifactCore::LocalizedText detailedDescription() const override
    {
        return static_cast<ArtifactCore::IDescribable*>(WorkspaceAutomationImplementation::describable())->detailedDescription();
    }
    QList<ArtifactCore::MethodDescription> methodDescriptions() const override
    {
        return static_cast<ArtifactCore::IDescribable*>(WorkspaceAutomationImplementation::describable())->methodDescriptions();
    }
    QVariant invokeMethod(QStringView name, const QVariantList& args) override
    {
        return WorkspaceAutomationImplementation::invokeMethod(name, args);
    }
};

} // namespace Artifact
