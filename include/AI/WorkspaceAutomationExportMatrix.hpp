#pragma once

#include <QJsonObject>
#include <QString>
#include <QVariant>

namespace Artifact::WorkspaceAutomationExportMatrix {

QVariantMap resolveExportMatrixCell(const QString& matrixJson,
                                               const QString& variantId,
                                               const QString& presetId,
                                               const QString& baseOutputPath);
QVariantList createExportMatrixJobs(const QString& matrixJson, const QString& baseOutputPath);
QVariantMap queueExportMatrixForCurrentComposition(const QString& matrixJson,
                                                              const QString& baseOutputPath);

} // namespace Artifact::WorkspaceAutomationExportMatrix
