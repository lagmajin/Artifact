#include "../../include/AI/WorkspaceAutomationExportMatrix.hpp"
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QVariant>

import Composition.ExportMatrix;
import Artifact.AI.WorkspaceAutomationQueueAccess;
import Artifact.Composition.Abstract;
import Artifact.Application.ActiveContextAccess;
import Artifact.Service.ActiveContext;
import Artifact.Service.Project;
import Utils.Id;

namespace Artifact::WorkspaceAutomationExportMatrix {

using namespace ArtifactCore;

QVariantMap resolveExportMatrixCell(const QString& matrixJson,
                                               const QString& variantId,
                                               const QString& presetId,
                                               const QString& baseOutputPath)
{
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(matrixJson.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return {
            {QStringLiteral("success"), false},
            {QStringLiteral("error"), QStringLiteral("Invalid matrix JSON")}
        };
    }

    const ArtifactCore::ExportMatrix matrix = ArtifactCore::ExportMatrix::fromJson(doc.object());
    const auto resolved = ArtifactCore::resolveExportMatrixCell(matrix, variantId, presetId, baseOutputPath);
    return {
        {QStringLiteral("success"), true},
        {QStringLiteral("cell"), resolved.toJson()}
    };
}

QVariantList createExportMatrixJobs(const QString& matrixJson, const QString& baseOutputPath)
{
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(matrixJson.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return {};
    }

    const ArtifactCore::ExportMatrix matrix = ArtifactCore::ExportMatrix::fromJson(doc.object());
    QVariantList jobs;
    for (const auto& variant : matrix.variants) {
        for (const auto& preset : matrix.presets) {
            const auto cell = ArtifactCore::resolveExportMatrixCell(matrix, variant.id, preset.id, baseOutputPath);
            if (!cell.enabled) {
                continue;
            }
            jobs.append(cell.toJson());
        }
    }
    return jobs;
}

QVariantMap queueExportMatrixForCurrentComposition(const QString& matrixJson,
                                                              const QString& baseOutputPath)
{
    auto* renderService = WorkspaceAutomationQueueAccess::instance();
    auto* context = applicationActiveContextService();
    auto comp = context ? context->activeComposition() : ArtifactCompositionPtr{};
    if (!comp) {
        if (auto* project = ArtifactProjectService::instance()) {
            comp = project->currentComposition().lock();
        }
    }
    if (!renderService || !comp) {
        return {
            {QStringLiteral("success"), false},
            {QStringLiteral("error"), QStringLiteral("No active composition or render service")}
        };
    }

    const QVariantList jobs = createExportMatrixJobs(matrixJson, baseOutputPath);
    if (jobs.isEmpty()) {
        return {
            {QStringLiteral("success"), false},
            {QStringLiteral("addedCount"), 0},
            {QStringLiteral("errorCode"), QStringLiteral("NO_ENABLED_EXPORTS")}
        };
    }
    int added = 0;
    for (const auto& jobValue : jobs) {
        const QJsonObject jobObj = QJsonDocument::fromVariant(jobValue).object();
        const QString exportName = jobObj.value(QStringLiteral("exportName")).toString();
        const QString outputPath = jobObj.value(QStringLiteral("outputPath")).toString();
        const QString format = jobObj.value(QStringLiteral("format")).toString();
        const QString codec = jobObj.value(QStringLiteral("codec")).toString();
        const int width = jobObj.value(QStringLiteral("width")).toInt();
        const int height = jobObj.value(QStringLiteral("height")).toInt();
        const double fps = jobObj.value(QStringLiteral("fps")).toDouble();
        const int bitrateKbps = jobObj.value(QStringLiteral("bitrateKbps")).toInt();

        renderService->addRenderQueueForComposition(comp->id().toString(), exportName);
        const int jobIndex = renderService->jobCount() - 1;
        if (jobIndex < 0) {
            continue;
        }
        if (!outputPath.isEmpty()) {
            renderService->setJobOutputPathAt(jobIndex, outputPath);
        }
        renderService->setJobOutputSettingsAt(jobIndex, format, codec, width, height, fps, bitrateKbps);
        ++added;
    }

    return {
        {QStringLiteral("success"), added == jobs.size()},
        {QStringLiteral("requestedCount"), jobs.size()},
        {QStringLiteral("addedCount"), added},
        {QStringLiteral("failedCount"), jobs.size() - added}
    };
}

} // namespace Artifact::WorkspaceAutomationExportMatrix
