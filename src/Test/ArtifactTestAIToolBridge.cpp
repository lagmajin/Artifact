module;
#include "../../include/Test/ArtifactTestRenderContracts.hpp"

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVariant>

export module Artifact.Test.AIToolBridge;

import Core.AI.Context;
import Core.AI.CommandSandbox;
import Core.AI.Describable;
import Core.AI.McpBridge;
import Core.AI.PromptGenerator;
import Core.AI.ToolBridge;
import Artifact.AI.WorkspaceAutomation;
import Asset.Importer;
import AssetType;

namespace {

struct TestReport {
    int failures = 0;

    void check(bool condition, const QString& label)
    {
        if (!condition) {
            ++failures;
            qWarning().noquote() << "[AI Test][FAIL]" << label;
        } else {
            qInfo().noquote() << "[AI Test][OK]" << label;
        }
    }
};

class DummyToolHost : public ArtifactCore::IDescribable {
public:
    QString className() const override { return QStringLiteral("DummyToolHost"); }

    ArtifactCore::LocalizedText briefDescription() const override
    {
        return ArtifactCore::IDescribable::loc(
            "A tiny test tool host for AI bridge validation.",
            "AI bridge validation test tool host.",
            {});
    }

    QList<ArtifactCore::MethodDescription> methodDescriptions() const override
    {
        ArtifactCore::MethodDescription method;
        method.name = QStringLiteral("echo");
        method.description = ArtifactCore::IDescribable::loc(
            "Echo the first argument back to the caller.",
            "Echo the first argument back to the caller.",
            {});
        method.returnType = QStringLiteral("QString");
        method.parameterNames = {QStringLiteral("message")};
        method.parameterTypes = {QStringLiteral("QString")};
        method.returnDescription = ArtifactCore::IDescribable::loc(
            "The echoed message.",
            "The echoed message.",
            {});
        return {method};
    }

    QVariant invokeMethod(QStringView name, const QVariantList& args) override
    {
        if (name == QStringLiteral("echo")) {
            if (args.isEmpty()) {
                return QVariant(QStringLiteral("<empty>"));
            }
            return args.first();
        }
        return {};
    }
};

class BrokenToolHost : public ArtifactCore::IDescribable {
public:
    QString className() const override { return QStringLiteral("BrokenToolHost"); }

    ArtifactCore::LocalizedText briefDescription() const override
    {
        return ArtifactCore::IDescribable::loc(
            "An intentionally malformed tool host.",
            "An intentionally malformed tool host.",
            {});
    }

    QList<ArtifactCore::MethodDescription> methodDescriptions() const override
    {
        ArtifactCore::MethodDescription method;
        method.name = QString();
        method.description = ArtifactCore::IDescribable::loc(
            "Broken method entry that should be skipped.",
            "Broken method entry that should be skipped.",
            {});
        method.returnType = QStringLiteral("void");
        return {method};
    }
};

static QJsonObject findTool(const QJsonArray& tools, const QString& component, const QString& method)
{
    for (const QJsonValue& value : tools) {
        const QJsonObject tool = value.toObject();
        if (tool.value(QStringLiteral("component")).toString() == component &&
            tool.value(QStringLiteral("method")).toString() == method) {
            return tool;
        }
    }
    return {};
}

} // namespace

export namespace Artifact {

int runAIToolBridgeTests()
{
    Artifact::WorkspaceAutomation::ensureRegistered();
    static ArtifactCore::AutoRegisterDescribable<DummyToolHost> dummyRegistration(QStringLiteral("DummyToolHost"));
    static ArtifactCore::AutoRegisterDescribable<BrokenToolHost> brokenRegistration(QStringLiteral("BrokenToolHost"));

    TestReport report;

    const QJsonDocument schemaDoc =
        QJsonDocument::fromJson(ArtifactCore::AIPromptGenerator::generateToolSchemaJson());
    report.check(schemaDoc.isObject(), QStringLiteral("schema is valid JSON object"));

    const QJsonObject schema = schemaDoc.object();
    const QJsonArray tools = schema.value(QStringLiteral("tools")).toArray();
    report.check(!tools.isEmpty(), QStringLiteral("schema exposes at least one tool"));

    const QJsonObject dummyTool = findTool(tools, QStringLiteral("DummyToolHost"), QStringLiteral("echo"));
    report.check(!dummyTool.isEmpty(), QStringLiteral("dummy tool is present in schema"));
    report.check(dummyTool.value(QStringLiteral("parameters")).toArray().size() == 1,
                 QStringLiteral("dummy tool has exactly one parameter"));

    const QJsonObject brokenTool = findTool(tools, QStringLiteral("BrokenToolHost"), QString());
    report.check(brokenTool.isEmpty(), QStringLiteral("malformed tool entries are skipped"));

    const QJsonObject workspaceTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("workspaceSnapshot"));
    report.check(!workspaceTool.isEmpty(), QStringLiteral("workspace automation tool is present in schema"));

    const QJsonObject createCompositionTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("createComposition"));
    report.check(!createCompositionTool.isEmpty(), QStringLiteral("workspace automation exposes composition creation"));

    const QJsonObject currentLayersTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("listCurrentCompositionLayers"));
    report.check(!currentLayersTool.isEmpty(), QStringLiteral("workspace automation exposes layer inspection"));

    const QJsonObject addImageLayerTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("addImageLayerToCurrentComposition"));
    report.check(!addImageLayerTool.isEmpty(), QStringLiteral("workspace automation exposes image layer creation"));

    const QJsonObject addSvgLayerTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("addSvgLayerToCurrentComposition"));
    report.check(!addSvgLayerTool.isEmpty(), QStringLiteral("workspace automation exposes svg layer creation"));

    const QJsonObject addAudioLayerTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("addAudioLayerToCurrentComposition"));
    report.check(!addAudioLayerTool.isEmpty(), QStringLiteral("workspace automation exposes audio layer creation"));

    const QJsonObject addAudioDeClickRangeTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("addAudioDeClickRange"));
    report.check(!addAudioDeClickRangeTool.isEmpty(), QStringLiteral("workspace automation exposes audio de-click range add"));

    const QJsonObject clearAudioDeClickRangesTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("clearAudioDeClickRanges"));
    report.check(!clearAudioDeClickRangesTool.isEmpty(), QStringLiteral("workspace automation exposes audio de-click range clear"));

    const QJsonObject getAudioDeClickRangesTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("getAudioDeClickRanges"));
    report.check(!getAudioDeClickRangesTool.isEmpty(), QStringLiteral("workspace automation exposes audio de-click range query"));

    const QJsonObject setAudioDeClickSettingsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setAudioDeClickSettings"));
    report.check(!setAudioDeClickSettingsTool.isEmpty(), QStringLiteral("workspace automation exposes audio de-click settings"));

    const QJsonObject getAudioDeClickSettingsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("getAudioDeClickSettings"));
    report.check(!getAudioDeClickSettingsTool.isEmpty(), QStringLiteral("workspace automation exposes audio de-click settings query"));

    const QJsonObject setAudioLayerTrimTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setAudioLayerTrim"));
    report.check(!setAudioLayerTrimTool.isEmpty(), QStringLiteral("workspace automation exposes audio layer trim edit"));

    const QJsonObject getAudioLayerTrimTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("getAudioLayerTrim"));
    report.check(!getAudioLayerTrimTool.isEmpty(), QStringLiteral("workspace automation exposes audio layer trim query"));

    const QJsonObject setAudioLayerPlaybackRateTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setAudioLayerPlaybackRate"));
    report.check(!setAudioLayerPlaybackRateTool.isEmpty(), QStringLiteral("workspace automation exposes audio layer playback rate edit"));

    const QJsonObject getAudioLayerPlaybackRateTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("getAudioLayerPlaybackRate"));
    report.check(!getAudioLayerPlaybackRateTool.isEmpty(), QStringLiteral("workspace automation exposes audio layer playback rate query"));

    const QJsonObject playbackAudioDiagnosticsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("getPlaybackAudioDiagnostics"));
    report.check(!playbackAudioDiagnosticsTool.isEmpty(), QStringLiteral("workspace automation exposes playback audio diagnostics"));
    report.check(playbackAudioDiagnosticsTool.value(QStringLiteral("returnType")).toString() == QStringLiteral("QVariantMap"),
                 QStringLiteral("playback audio diagnostics returns a result map"));
    const QString playbackAudioDiagnosticsDescription = playbackAudioDiagnosticsTool.value(QStringLiteral("description")).toString();
    report.check(playbackAudioDiagnosticsDescription.contains(QStringLiteral("clipping"), Qt::CaseInsensitive),
                 QStringLiteral("playback audio diagnostics describes clipping state"));
    report.check(playbackAudioDiagnosticsDescription.contains(QStringLiteral("health"), Qt::CaseInsensitive),
                 QStringLiteral("playback audio diagnostics describes current health"));
    report.check(playbackAudioDiagnosticsDescription.contains(QStringLiteral("reason"), Qt::CaseInsensitive),
                 QStringLiteral("playback audio diagnostics describes health reason"));

    const QJsonObject addTextLayerTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("addTextLayerToCurrentComposition"));
    report.check(!addTextLayerTool.isEmpty(), QStringLiteral("workspace automation exposes text layer creation"));

    const QJsonObject addNullLayerTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("addNullLayerToCurrentComposition"));
    report.check(!addNullLayerTool.isEmpty(), QStringLiteral("workspace automation exposes null layer creation"));

    const QJsonObject addSolidLayerTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("addSolidLayerToCurrentComposition"));
    report.check(!addSolidLayerTool.isEmpty(), QStringLiteral("workspace automation exposes solid layer creation"));

    const QJsonObject createProjectTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("createProject"));
    report.check(!createProjectTool.isEmpty(), QStringLiteral("workspace automation exposes project creation"));
    report.check(createProjectTool.value(QStringLiteral("returnType")).toString() == QStringLiteral("QVariantMap"),
                 QStringLiteral("project creation returns a result map"));

    const QJsonObject getLayerEffectsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("getLayerEffects"));
    report.check(!getLayerEffectsTool.isEmpty(), QStringLiteral("workspace automation exposes layer effect listing"));

    const QJsonObject addLayerEffectTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("addLayerEffect"));
    report.check(!addLayerEffectTool.isEmpty(), QStringLiteral("workspace automation exposes layer effect add"));

    const QJsonObject removeLayerEffectTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("removeLayerEffect"));
    report.check(!removeLayerEffectTool.isEmpty(), QStringLiteral("workspace automation exposes layer effect removal"));

    const QJsonObject setLayerEffectParameterTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setLayerEffectParameter"));
    report.check(!setLayerEffectParameterTool.isEmpty(), QStringLiteral("workspace automation exposes layer effect parameter edit"));

    const QJsonObject setLayerEffectEnabledTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setLayerEffectEnabled"));
    report.check(!setLayerEffectEnabledTool.isEmpty(), QStringLiteral("workspace automation exposes layer effect enable toggle"));

    const QJsonObject moveLayerEffectTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("moveLayerEffect"));
    report.check(!moveLayerEffectTool.isEmpty(), QStringLiteral("workspace automation exposes layer effect reorder"));

    const QJsonObject duplicateLayerEffectTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("duplicateLayerEffect"));
    report.check(!duplicateLayerEffectTool.isEmpty(), QStringLiteral("workspace automation exposes layer effect duplication"));

    const QJsonObject saveLayerEffectPresetTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("saveLayerEffectPreset"));
    report.check(!saveLayerEffectPresetTool.isEmpty(), QStringLiteral("workspace automation exposes layer effect preset save"));

    const QJsonObject loadLayerEffectPresetTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("loadLayerEffectPreset"));
    report.check(!loadLayerEffectPresetTool.isEmpty(), QStringLiteral("workspace automation exposes layer effect preset load"));

    const QJsonObject listLayerEffectPresetsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("listLayerEffectPresets"));
    report.check(!listLayerEffectPresetsTool.isEmpty(), QStringLiteral("workspace automation exposes effect preset listing"));

    const QJsonObject recentLayerEffectPresetsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("recentLayerEffectPresets"));
    report.check(!recentLayerEffectPresetsTool.isEmpty(), QStringLiteral("workspace automation exposes effect preset recent history"));

    const QJsonObject workspaceDiagnosticsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("workspaceDiagnostics"));
    report.check(!workspaceDiagnosticsTool.isEmpty(), QStringLiteral("workspace automation exposes diagnostics summary"));

    const QJsonObject agentContractTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("agentContract"));
    report.check(!agentContractTool.isEmpty(), QStringLiteral("workspace automation exposes the AI agent contract"));
    const QJsonObject agentPreflightTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("agentPreflight"));
    report.check(!agentPreflightTool.isEmpty(), QStringLiteral("workspace automation exposes the AI preflight"));

    const QVariantMap agentContract = WorkspaceAutomation::instance()
        .invokeMethod(QStringLiteral("agentContract"), {}).toMap();
    report.check(agentContract.value(QStringLiteral("contractVersion")).toString() == QStringLiteral("1"),
                 QStringLiteral("AI agent contract has a stable version"));
    const QVariantMap preflight = WorkspaceAutomation::instance()
        .invokeMethod(QStringLiteral("agentPreflight"), {}).toMap();
    report.check(preflight.value(QStringLiteral("readOnly")).toBool(),
                 QStringLiteral("AI preflight is explicitly read-only"));
    report.check(preflight.contains(QStringLiteral("workspace")) &&
                     preflight.contains(QStringLiteral("diagnostics")) &&
                     preflight.contains(QStringLiteral("contract")) &&
                     !preflight.value(QStringLiteral("observedAtUtc")).toString().isEmpty(),
                 QStringLiteral("AI preflight contains state, diagnostics, contract, and observation time"));

    const QJsonObject setKeyframeTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setKeyframe"));
    report.check(!setKeyframeTool.isEmpty(), QStringLiteral("workspace automation exposes keyframe creation"));
    report.check(setKeyframeTool.value(QStringLiteral("returnType")).toString() == QStringLiteral("QVariantMap"),
                 QStringLiteral("keyframe creation returns a result map"));

    const QJsonObject deleteKeyframeTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("deleteKeyframe"));
    report.check(!deleteKeyframeTool.isEmpty(), QStringLiteral("workspace automation exposes keyframe deletion"));
    report.check(deleteKeyframeTool.value(QStringLiteral("returnType")).toString() == QStringLiteral("QVariantMap"),
                 QStringLiteral("keyframe deletion returns a result map"));

    const QJsonObject keyframeSummaryTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("getLayerKeyframeSummary"));
    report.check(!keyframeSummaryTool.isEmpty(), QStringLiteral("workspace automation exposes keyframe summaries"));

    const QJsonObject batchKeyframeTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("batchSetKeyframes"));
    report.check(!batchKeyframeTool.isEmpty(), QStringLiteral("workspace automation exposes batch keyframe setting"));

    const QJsonObject createGroupLayerTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("createGroupLayer"));
    report.check(!createGroupLayerTool.isEmpty(), QStringLiteral("workspace automation exposes group creation"));
    report.check(createGroupLayerTool.value(QStringLiteral("returnType")).toString() == QStringLiteral("QVariantMap"),
                 QStringLiteral("group creation returns a result map"));

    const QJsonObject moveLayersToGroupTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("moveLayersToGroup"));
    report.check(!moveLayersToGroupTool.isEmpty(), QStringLiteral("workspace automation exposes group reparenting"));
    report.check(moveLayersToGroupTool.value(QStringLiteral("returnType")).toString() == QStringLiteral("QVariantMap"),
                 QStringLiteral("group reparenting returns a result map"));

    const QJsonObject ungroupLayersTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("ungroupLayers"));
    report.check(!ungroupLayersTool.isEmpty(), QStringLiteral("workspace automation exposes ungrouping"));
    report.check(ungroupLayersTool.value(QStringLiteral("returnType")).toString() == QStringLiteral("QVariantMap"),
                 QStringLiteral("ungrouping returns a result map"));

    const QJsonObject setVisibilityTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setLayerVisibleInCurrentComposition"));
    report.check(!setVisibilityTool.isEmpty(), QStringLiteral("workspace automation exposes layer visibility editing"));

    const QJsonObject replaceSourceTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("replaceLayerSourceInCurrentComposition"));
    report.check(!replaceSourceTool.isEmpty(), QStringLiteral("workspace automation exposes source replacement"));

    const QJsonObject splitLayerTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("splitLayerAtCurrentTime"));
    report.check(!splitLayerTool.isEmpty(), QStringLiteral("workspace automation exposes split-at-time"));

    const QJsonObject duplicateCompositionTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("duplicateComposition"));
    report.check(!duplicateCompositionTool.isEmpty(), QStringLiteral("workspace automation exposes composition duplication"));

    const QJsonObject compositionRemovalMessageTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("compositionRemovalConfirmationMessage"));
    report.check(!compositionRemovalMessageTool.isEmpty(), QStringLiteral("workspace automation exposes composition removal confirmation"));

    const QJsonObject removeCompositionTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("removeCompositionWithRenderQueueCleanup"));
    report.check(!removeCompositionTool.isEmpty(), QStringLiteral("workspace automation exposes composition removal"));

    const QJsonObject removeAssetsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("removeAllAssets"));
    report.check(!removeAssetsTool.isEmpty(), QStringLiteral("workspace automation exposes asset clearing"));

    const QJsonObject renderQueueJobTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("renderQueueJobByIndex"));
    report.check(!renderQueueJobTool.isEmpty(), QStringLiteral("workspace automation exposes render queue job lookup"));

    const QJsonObject renderQueueJobStatusTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("renderQueueJobStatusAt"));
    report.check(!renderQueueJobStatusTool.isEmpty(), QStringLiteral("workspace automation exposes render queue job status lookup"));

    const QJsonObject renderQueueJobProgressTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("renderQueueJobProgressAt"));
    report.check(!renderQueueJobProgressTool.isEmpty(), QStringLiteral("workspace automation exposes render queue job progress lookup"));

    const QJsonObject renderQueueJobErrorTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("renderQueueJobErrorMessageAt"));
    report.check(!renderQueueJobErrorTool.isEmpty(), QStringLiteral("workspace automation exposes render queue job error lookup"));

    const QJsonObject duplicateQueueTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("duplicateRenderQueueAt"));
    report.check(!duplicateQueueTool.isEmpty(), QStringLiteral("workspace automation exposes render queue duplication"));

    const QJsonObject moveQueueTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("moveRenderQueue"));
    report.check(!moveQueueTool.isEmpty(), QStringLiteral("workspace automation exposes render queue move"));

    const QJsonObject removeQueueAtTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("removeRenderQueueAt"));
    report.check(!removeQueueAtTool.isEmpty(), QStringLiteral("workspace automation exposes render queue removal"));

    const QJsonObject setQueueNameTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setRenderQueueJobNameAt"));
    report.check(!setQueueNameTool.isEmpty(), QStringLiteral("workspace automation exposes render queue rename"));

    const QJsonObject setQueueOutputTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setRenderQueueJobOutputPathAt"));
    report.check(!setQueueOutputTool.isEmpty(), QStringLiteral("workspace automation exposes render queue output path editing"));

    const QJsonObject setQueueRangeTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setRenderQueueJobFrameRangeAt"));
    report.check(!setQueueRangeTool.isEmpty(), QStringLiteral("workspace automation exposes render queue frame range editing"));

    const QJsonObject setQueueOutputSettingsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setRenderQueueJobOutputSettingsAt"));
    report.check(!setQueueOutputSettingsTool.isEmpty(), QStringLiteral("workspace automation exposes render queue output settings editing"));

    const QJsonObject setQueueIntegratedTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setRenderQueueJobIntegratedRenderEnabledAt"));
    report.check(!setQueueIntegratedTool.isEmpty(), QStringLiteral("workspace automation exposes render queue integrated toggle"));

    const QJsonObject setQueueBackendTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setRenderQueueJobRenderBackendAt"));
    report.check(!setQueueBackendTool.isEmpty(), QStringLiteral("workspace automation exposes render queue backend editing"));

    const QJsonObject setQueueAudioPathTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setRenderQueueJobAudioSourcePathAt"));
    report.check(!setQueueAudioPathTool.isEmpty(), QStringLiteral("workspace automation exposes render queue audio path editing"));

    const QJsonObject setQueueAudioCodecTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setRenderQueueJobAudioCodecAt"));
    report.check(!setQueueAudioCodecTool.isEmpty(), QStringLiteral("workspace automation exposes render queue audio codec editing"));

    const QJsonObject setQueueAudioBitrateTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("setRenderQueueJobAudioBitrateKbpsAt"));
    report.check(!setQueueAudioBitrateTool.isEmpty(), QStringLiteral("workspace automation exposes render queue audio bitrate editing"));

    const QJsonObject playbackSetInPointTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("playbackSetInPoint"));
    report.check(!playbackSetInPointTool.isEmpty(), QStringLiteral("workspace automation exposes playback in-point editing"));

    const QJsonObject playbackSetOutPointTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("playbackSetOutPoint"));
    report.check(!playbackSetOutPointTool.isEmpty(), QStringLiteral("workspace automation exposes playback out-point editing"));

    const QJsonObject playbackNextMarkerTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("playbackGoToNextMarker"));
    report.check(!playbackNextMarkerTool.isEmpty(), QStringLiteral("workspace automation exposes marker navigation"));

    const QJsonObject playbackPrevMarkerTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("playbackGoToPreviousMarker"));
    report.check(!playbackPrevMarkerTool.isEmpty(), QStringLiteral("workspace automation exposes previous marker navigation"));

    const QJsonObject playbackAddMarkerTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("playbackAddMarker"));
    report.check(!playbackAddMarkerTool.isEmpty(), QStringLiteral("workspace automation exposes marker creation"));

    const QJsonObject playbackClearMarkersTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("playbackClearAllMarkers"));
    report.check(!playbackClearMarkersTool.isEmpty(), QStringLiteral("workspace automation exposes marker clearing"));

    const QJsonObject playbackClearPointsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("playbackClearAllPoints"));
    report.check(!playbackClearPointsTool.isEmpty(), QStringLiteral("workspace automation exposes point clearing"));

    const QJsonObject playbackNextChapterTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("playbackGoToNextChapter"));
    report.check(!playbackNextChapterTool.isEmpty(), QStringLiteral("workspace automation exposes next chapter navigation"));

    const QJsonObject playbackPrevChapterTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("playbackGoToPreviousChapter"));
    report.check(!playbackPrevChapterTool.isEmpty(), QStringLiteral("workspace automation exposes previous chapter navigation"));

    const QJsonObject playbackAddChapterTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("playbackAddChapter"));
    report.check(!playbackAddChapterTool.isEmpty(), QStringLiteral("workspace automation exposes chapter creation"));

    const QJsonObject exportCompositionTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("exportComposition"));
    report.check(!exportCompositionTool.isEmpty(), QStringLiteral("workspace automation exposes composition export"));

    const QJsonObject exportCurrentCompositionTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("exportCurrentComposition"));
    report.check(!exportCurrentCompositionTool.isEmpty(), QStringLiteral("workspace automation exposes current composition export"));

    const QJsonObject supportedExportFormatsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("getSupportedExportFormats"));
    report.check(!supportedExportFormatsTool.isEmpty(), QStringLiteral("workspace automation exposes supported export formats"));

    const QJsonObject defaultCodecTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("getDefaultCodecForFormat"));
    report.check(!defaultCodecTool.isEmpty(), QStringLiteral("workspace automation exposes default export codec lookup"));

    const QJsonObject resetQueueJobTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("resetRenderQueueJobForRerun"));
    report.check(!resetQueueJobTool.isEmpty(), QStringLiteral("workspace automation exposes render queue rerun reset"));

    const QJsonObject resetQueueJobsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("resetCompletedAndFailedRenderQueueJobsForRerun"));
    report.check(!resetQueueJobsTool.isEmpty(), QStringLiteral("workspace automation exposes render queue batch rerun reset"));

    const QJsonObject startQueueAtTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("startRenderQueueAt"));
    report.check(!startQueueAtTool.isEmpty(), QStringLiteral("workspace automation exposes render queue start by index"));

    const QJsonObject pauseQueueAtTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("pauseRenderQueueAt"));
    report.check(!pauseQueueAtTool.isEmpty(), QStringLiteral("workspace automation exposes render queue pause by index"));

    const QJsonObject cancelQueueAtTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("cancelRenderQueueAt"));
    report.check(!cancelQueueAtTool.isEmpty(), QStringLiteral("workspace automation exposes render queue cancel by index"));

    const QJsonObject findProjectItemTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("findProjectItemById"));
    report.check(!findProjectItemTool.isEmpty(), QStringLiteral("workspace automation exposes project item lookup"));

    const QJsonObject projectItemPathTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("projectItemPathById"));
    report.check(!projectItemPathTool.isEmpty(), QStringLiteral("workspace automation exposes project item path lookup"));

    const QJsonObject projectItemRemovalMessageTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("projectItemRemovalConfirmationMessage"));
    report.check(!projectItemRemovalMessageTool.isEmpty(), QStringLiteral("workspace automation exposes project item removal confirmation"));

    const QJsonObject renameProjectItemTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("renameProjectItemById"));
    report.check(!renameProjectItemTool.isEmpty(), QStringLiteral("workspace automation exposes project item rename"));

    const QJsonObject moveProjectItemTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("moveProjectItemToFolder"));
    report.check(!moveProjectItemTool.isEmpty(), QStringLiteral("workspace automation exposes project item move"));

    const QJsonObject batchRenameProjectItemsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("batchRenameProjectItems"));
    report.check(!batchRenameProjectItemsTool.isEmpty(), QStringLiteral("workspace automation exposes batch project rename"));

    const QJsonObject batchMoveProjectItemsTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("batchMoveProjectItemsToFolder"));
    report.check(!batchMoveProjectItemsTool.isEmpty(), QStringLiteral("workspace automation exposes batch project move"));

    const QJsonObject createFolderTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("createFolderInProject"));
    report.check(!createFolderTool.isEmpty(), QStringLiteral("workspace automation exposes project folder creation"));

    const QJsonObject removeProjectItemTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("removeProjectItemById"));
    report.check(!removeProjectItemTool.isEmpty(), QStringLiteral("workspace automation exposes project item removal"));

    const QJsonObject relinkFootageTool = findTool(tools, QStringLiteral("WorkspaceAutomation"), QStringLiteral("relinkFootageByPath"));
    report.check(!relinkFootageTool.isEmpty(), QStringLiteral("workspace automation exposes relink by path"));
    report.check(ArtifactCore::AssetImporter::detectType(QStringLiteral("model.obj")) ==
                     ArtifactCore::AssetType::Model,
                 QStringLiteral("3D model extension is classified as model asset"));
    report.check(ArtifactCore::AssetImporter::isSupported(QStringLiteral("gltf")),
                 QStringLiteral("supported 3D importer format is advertised"));
    report.check(!ArtifactCore::AssetImporter::isSupported(QStringLiteral("blend")),
                 QStringLiteral("unsupported 3D container is not advertised"));

    QJsonObject parsedToolCall;
    const bool parsed = ArtifactCore::ToolBridge::tryParseToolCall(
        QStringLiteral("```json\n{\"tool\":{\"class\":\"DummyToolHost\",\"method\":\"echo\",\"arguments\":[\"hello\"]}}\n```"),
        &parsedToolCall);
    report.check(parsed, QStringLiteral("wrapped tool call parses"));
    report.check(parsedToolCall.value(QStringLiteral("class")).toString() == QStringLiteral("DummyToolHost"),
                 QStringLiteral("parsed tool call preserves class"));
    report.check(parsedToolCall.value(QStringLiteral("arguments")).toArray().size() == 1,
                 QStringLiteral("parsed tool call preserves arguments"));

    const ArtifactCore::ToolBridgeResult toolResult =
        ArtifactCore::ToolBridge::executeToolCall(parsedToolCall);
    report.check(toolResult.handled, QStringLiteral("dummy tool executes"));
    report.check(toolResult.value.toString() == QStringLiteral("hello"),
                 QStringLiteral("dummy tool returns echoed value"));

    QJsonObject invalidToolCall;
    invalidToolCall[QStringLiteral("class")] = QStringLiteral("DummyToolHost");
    invalidToolCall[QStringLiteral("method")] = QString();
    const ArtifactCore::ToolBridgeResult invalidResult =
        ArtifactCore::ToolBridge::executeToolCall(invalidToolCall);
    report.check(!invalidResult.handled, QStringLiteral("invalid tool call is rejected"));

    ArtifactCore::AIContext context;
    context.setProjectSummary(QStringLiteral("Project Summary"));
    context.setActiveCompositionId(QStringLiteral("comp-1"));
    context.setActiveCompositionName(QStringLiteral("Main Comp"));
    context.addSelectedLayer(QStringLiteral("Layer A"));
    context.addCompositionName(QStringLiteral("Comp A"));
    context.setCompositionCount(1);
    context.setTotalLayerCount(4);
    context.setTotalEffectCount(2);
    context.setHeavyCompositionCount(0);
    context.addHeavyCompositionName(QStringLiteral("Heavy"));
    context.logUserAction(ArtifactCore::AIContext::ActionType::SelectLayer,
                          QStringLiteral("layer-1"),
                          QStringLiteral("Selected a layer"));

    const ArtifactCore::AIContext restored = ArtifactCore::AIContext::fromJson(context.toJson());
    report.check(restored.projectSummary() == context.projectSummary(),
                 QStringLiteral("AIContext project summary roundtrips"));
    report.check(restored.activeCompositionId() == context.activeCompositionId(),
                 QStringLiteral("AIContext active composition id roundtrips"));
    report.check(restored.selectedLayers().size() == context.selectedLayers().size(),
                 QStringLiteral("AIContext selected layers roundtrip"));
    report.check(!restored.recentActions().empty() &&
                     restored.recentActions().front().timestampMs > 0,
                 QStringLiteral("AIContext action timestamp is preserved"));

    const QJsonObject initRequest{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), 1},
        {QStringLiteral("method"), QStringLiteral("initialize")},
        {QStringLiteral("params"), QJsonObject{{QStringLiteral("context"), context.toJson()}}}
    };
    const QJsonObject initResponse = ArtifactCore::McpBridge::handleRequest(initRequest, context);
    report.check(initResponse.contains(QStringLiteral("result")),
                 QStringLiteral("MCP initialize returns a result"));
    report.check(initResponse.value(QStringLiteral("result")).toObject()
                     .value(QStringLiteral("context")).toObject()
                     .value(QStringLiteral("projectSummary")).toString() == QStringLiteral("Project Summary"),
                 QStringLiteral("MCP initialize echoes context"));

    const QJsonObject listRequest{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), 2},
        {QStringLiteral("method"), QStringLiteral("tools/list")},
        {QStringLiteral("params"), QJsonObject{{QStringLiteral("context"), context.toJson()}}}
    };
    const QJsonObject listResponse = ArtifactCore::McpBridge::handleRequest(listRequest, context);
    report.check(listResponse.contains(QStringLiteral("result")),
                 QStringLiteral("MCP tools/list returns a result"));
    report.check(!listResponse.value(QStringLiteral("result")).toObject()
                      .value(QStringLiteral("tools")).toArray().isEmpty(),
                 QStringLiteral("MCP tools/list exposes tools"));

    const QJsonObject callRequest{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), 3},
        {QStringLiteral("method"), QStringLiteral("tools/call")},
        {QStringLiteral("params"),
         QJsonObject{
             {QStringLiteral("context"), context.toJson()},
             {QStringLiteral("tool"),
              QJsonObject{{QStringLiteral("class"), QStringLiteral("DummyToolHost")},
                          {QStringLiteral("method"), QStringLiteral("echo")},
                          {QStringLiteral("arguments"), QJsonArray{QStringLiteral("bridge")}}}}
         }}
    };
    const QJsonObject callResponse = ArtifactCore::McpBridge::handleRequest(callRequest, context);
    report.check(callResponse.contains(QStringLiteral("result")),
                 QStringLiteral("MCP tools/call returns a result"));
    report.check(callResponse.value(QStringLiteral("result")).toObject()
                     .value(QStringLiteral("handled")).toBool(),
                 QStringLiteral("MCP tools/call executes the tool"));

    const QVariant workspaceSnapshotVariant =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("workspaceSnapshot"), {});
    const QVariantMap workspaceSnapshot = workspaceSnapshotVariant.toMap();
    report.check(workspaceSnapshot.contains(QStringLiteral("project")),
                 QStringLiteral("workspace snapshot includes project state"));

    const QVariant removalMessageVariant =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("compositionRemovalConfirmationMessage"),
                                                     {QStringLiteral("comp-1")});
    report.check(removalMessageVariant.typeId() == QMetaType::QString,
                 QStringLiteral("composition removal confirmation returns text"));

    const QVariant missingItemVariant =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("findProjectItemById"),
                                                     {QStringLiteral("missing-item")});
    report.check(missingItemVariant.typeId() == QMetaType::QVariantMap,
                 QStringLiteral("project item lookup returns a snapshot map"));

    const QVariant missingItemPathVariant =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("projectItemPathById"),
                                                     {QStringLiteral("missing-item")});
    report.check(missingItemPathVariant.typeId() == QMetaType::QVariantList,
                 QStringLiteral("project item path lookup returns a list"));

    const QVariant createFolderResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("createFolderInProject"),
                                                     {QStringLiteral("AI Test Folder"), QString()});
    report.check(createFolderResult.typeId() == QMetaType::Bool,
                 QStringLiteral("folder creation returns a boolean"));

    const QVariant queueJobVariant =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("renderQueueJobByIndex"),
                                                     {0});
    report.check(queueJobVariant.typeId() == QMetaType::QVariantMap,
                 QStringLiteral("render queue job lookup returns a snapshot map"));

    const QVariant queueStatusVariant =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("renderQueueJobStatusAt"),
                                                     {0});
    report.check(queueStatusVariant.typeId() == QMetaType::QString,
                 QStringLiteral("render queue job status lookup returns text"));

    const QVariant queueProgressVariant =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("renderQueueJobProgressAt"),
                                                     {0});
    report.check(queueProgressVariant.typeId() == QMetaType::Int,
                 QStringLiteral("render queue job progress lookup returns an int"));

    const QVariant queueErrorVariant =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("renderQueueJobErrorMessageAt"),
                                                     {0});
    report.check(queueErrorVariant.typeId() == QMetaType::QString,
                 QStringLiteral("render queue job error lookup returns text"));

    const QVariant createProjectVariant =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("createProject"),
                                                     {QStringLiteral("AI Test Project")});
    report.check(createProjectVariant.typeId() == QMetaType::QVariantMap,
                 QStringLiteral("project creation invocation returns a result map"));
    report.check(createProjectVariant.toMap().contains(QStringLiteral("success")),
                 QStringLiteral("project creation result exposes success"));

    const QVariant createGroupLayerVariant =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("createGroupLayer"),
                                                     {QStringLiteral("AI Test Group")});
    report.check(createGroupLayerVariant.typeId() == QMetaType::QVariantMap,
                 QStringLiteral("group creation invocation returns a result map"));

    const QVariant setKeyframeVariant =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("setKeyframe"),
                                                     {QStringLiteral("missing-layer"),
                                                      QStringLiteral("transform.position.x"),
                                                      0,
                                                      1.0});
    report.check(setKeyframeVariant.typeId() == QMetaType::QVariantMap,
                 QStringLiteral("keyframe creation invocation returns a result map"));

    const QVariant supportedExportFormatsVariant =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("getSupportedExportFormats"),
                                                     {});
    report.check(supportedExportFormatsVariant.typeId() == QMetaType::QStringList,
                 QStringLiteral("supported export formats lookup returns a string list"));

    const QVariant defaultExportCodecVariant =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("getDefaultCodecForFormat"),
                                                     {QStringLiteral("mp4")});
    report.check(defaultExportCodecVariant.typeId() == QMetaType::QString,
                 QStringLiteral("default export codec lookup returns text"));

    const QVariant playbackClearPointsResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("playbackClearAllPoints"),
                                                     {});
    report.check(playbackClearPointsResult.typeId() == QMetaType::Bool,
                 QStringLiteral("playback point clearing returns a boolean"));

    const QVariant playbackNextChapterResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("playbackGoToNextChapter"),
                                                     {});
    report.check(playbackNextChapterResult.typeId() == QMetaType::Bool,
                 QStringLiteral("chapter navigation returns a boolean"));

    const QVariant playbackPrevChapterResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("playbackGoToPreviousChapter"),
                                                     {});
    report.check(playbackPrevChapterResult.typeId() == QMetaType::Bool,
                 QStringLiteral("previous chapter navigation returns a boolean"));

    const QVariant setQueueOutputSettingsResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("setRenderQueueJobOutputSettingsAt"),
                                                     {0, QStringLiteral("png"), QStringLiteral("h264"), QStringLiteral("high"), 1920, 1080, 30.0, 8000});
    report.check(setQueueOutputSettingsResult.typeId() == QMetaType::Bool,
                 QStringLiteral("render queue output settings edit returns a boolean"));

    const QVariant setQueueBackendResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("setRenderQueueJobRenderBackendAt"),
                                                     {0, QStringLiteral("auto")});
    report.check(setQueueBackendResult.typeId() == QMetaType::Bool,
                 QStringLiteral("render queue backend edit returns a boolean"));

    const QVariant setQueueAudioPathResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("setRenderQueueJobAudioSourcePathAt"),
                                                     {0, QStringLiteral("")});
    report.check(setQueueAudioPathResult.typeId() == QMetaType::Bool,
                 QStringLiteral("render queue audio path edit returns a boolean"));

    const QVariant setQueueAudioCodecResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("setRenderQueueJobAudioCodecAt"),
                                                     {0, QStringLiteral("aac")});
    report.check(setQueueAudioCodecResult.typeId() == QMetaType::Bool,
                 QStringLiteral("render queue audio codec edit returns a boolean"));

    const QVariant setQueueAudioBitrateResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("setRenderQueueJobAudioBitrateKbpsAt"),
                                                     {0, 128});
    report.check(setQueueAudioBitrateResult.typeId() == QMetaType::Bool,
                 QStringLiteral("render queue audio bitrate edit returns a boolean"));

    const QVariant resetQueueJobResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("resetRenderQueueJobForRerun"),
                                                     {0});
    report.check(resetQueueJobResult.typeId() == QMetaType::Bool,
                 QStringLiteral("render queue job rerun reset returns a boolean"));

    const QVariant resetQueueJobsResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("resetCompletedAndFailedRenderQueueJobsForRerun"),
                                                     {});
    report.check(resetQueueJobsResult.typeId() == QMetaType::Int,
                 QStringLiteral("render queue batch rerun reset returns an int"));

    const QVariant startQueueResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("startRenderQueueAt"),
                                                     {0});
    report.check(startQueueResult.typeId() == QMetaType::Bool,
                 QStringLiteral("render queue job start returns a boolean"));

    const QVariant pauseQueueResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("pauseRenderQueueAt"),
                                                     {0});
    report.check(pauseQueueResult.typeId() == QMetaType::Bool,
                 QStringLiteral("render queue job pause returns a boolean"));

    const QVariant cancelQueueResult =
        Artifact::WorkspaceAutomation().invokeMethod(QStringLiteral("cancelRenderQueueAt"),
                                                     {0});
    report.check(cancelQueueResult.typeId() == QMetaType::Bool,
                 QStringLiteral("render queue job cancel returns a boolean"));

    ArtifactCore::CommandSandbox& sandbox = ArtifactCore::CommandSandbox::instance();
    sandbox.resetPolicy();

#ifdef Q_OS_WIN
    const QString whereExecutable = QStandardPaths::findExecutable(QStringLiteral("where.exe"));
    report.check(!whereExecutable.isEmpty(), QStringLiteral("where.exe can be resolved"));
    if (!whereExecutable.isEmpty()) {
        sandbox.setAllowedPrograms(QStringList{whereExecutable});

        const QVariant dryRunResult =
            sandbox.dryRun(QStringLiteral("powershell.exe"),
                           QVariantList{QStringLiteral("-NoProfile"),
                                        QStringLiteral("-Command"),
                                        QStringLiteral("Write-Output sandbox")});
        const QVariantMap dryRunMap = dryRunResult.toMap();
        report.check(!dryRunMap.value(QStringLiteral("allowed")).toBool(),
                     QStringLiteral("shell programs are rejected by policy"));

        const QVariant allowedResult =
            sandbox.run(QStringLiteral("where.exe"),
                        QVariantList{QStringLiteral("/?")});
        const QVariantMap allowedMap = allowedResult.toMap();
        report.check(allowedMap.value(QStringLiteral("allowed")).toBool(),
                     QStringLiteral("allowed command passes policy"));
        report.check(allowedMap.value(QStringLiteral("ok")).toBool(),
                     QStringLiteral("allowed command executes successfully"));
        report.check(!allowedMap.value(QStringLiteral("stdout")).toString().trimmed().isEmpty(),
                     QStringLiteral("allowed command captures output"));
    }
#endif

    const QJsonObject pingRequest{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), 4},
        {QStringLiteral("method"), QStringLiteral("ping")}
    };
    const QJsonObject pingResponse = ArtifactCore::McpBridge::handleRequest(pingRequest, context);
    report.check(pingResponse.contains(QStringLiteral("result")),
                 QStringLiteral("MCP ping responds"));

    qInfo().noquote() << "[AI Test] failures:" << report.failures;
    return report.failures;
}

} // namespace Artifact

extern "C++" int Artifact::TestRenderContracts::runAIToolBridgeTests()
{
    return Artifact::runAIToolBridgeTests();
}
