#pragma once

#include <QString>
#include <QStringView>
#include <QVariant>

namespace Artifact::WorkspaceAutomationImplementation {

void ensureRegistered();
void* describable();
QVariant safeWriteAuditLogSnapshot();
QVariant saveSafeWriteAuditLog(const QString& path);
QVariant loadSafeWriteAuditLog(const QString& path);
QVariant invokeMethod(QStringView name, const QVariantList& args);

} // namespace Artifact::WorkspaceAutomationImplementation
