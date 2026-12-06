module;
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVector>
#include <QWidget>

module Artifact.Menu.File;

import Artifact.Composition.Abstract;
import Artifact.Composition.InitParams;
import Artifact.Layer.Abstract;
import Artifact.Layer.Factory;
import Artifact.Layer.InitParams;
import Artifact.Layer.NLETransitionBridge;
import Artifact.Service.Project;
import Frame.Position;
import NLE.Core;
import NLE.OTIO;
import Translation.Manager;
import Utils.String.UniString;

namespace Artifact {
namespace {
QString otioMenuText(const QString& key, const QString& fallback)
{
    return TranslationManager::instance().tr(key, fallback);
}
}

void importOtioTimelineFile(QWidget* parent)
{
    if (!parent) return;
    const QString filePath = QFileDialog::getOpenFileName(
        parent, otioMenuText(QStringLiteral("menu.file.import_otio_title"), QStringLiteral("OpenTimelineIOを読み込む")), QString(),
        QStringLiteral("OpenTimelineIO (*.otio);;All Files (*.*)"));
    if (filePath.isEmpty()) return;

    ArtifactCore::NLE::NLEProjectStore store;
    ArtifactCore::NLE::SequenceId sequenceId;
    QVector<QString> warnings;
    if (!ArtifactCore::NLE::OtioAdapter::importTimelineFile(
            store, filePath, &sequenceId, &warnings)) {
        QMessageBox::warning(parent, QStringLiteral("OpenTimelineIO"),
                             otioMenuText(QStringLiteral("dialog.import_otio.failed"), QStringLiteral("OTIOを読み込めませんでした。\n%1"))
                                 .arg(warnings.join(QStringLiteral("\n"))));
        return;
    }

    const auto* sequence = store.sequence(sequenceId);
    const int trackCount = sequence ? sequence->trackOrder.size() : 0;
    const int clipCount = sequence ? store.clipIdsInSequence(sequenceId).size() : 0;
    qint64 importedDuration = sequence ? sequence->duration.duration() : 0;
    int transitionCount = 0;
    int unsupportedTransitionCount = 0;
    if (sequence) {
        for (const auto& trackId : sequence->trackOrder) {
            const auto* track = store.track(trackId);
            if (!track) continue;
            transitionCount += track->transitions.size();
            for (const auto& transitionId : track->transitions) {
                const auto* transition = store.transition(transitionId);
                if (transition && transition->kind != ArtifactCore::NLE::TransitionKind::Cut &&
                    transition->kind != ArtifactCore::NLE::TransitionKind::Crossfade &&
                    transition->kind != ArtifactCore::NLE::TransitionKind::Dissolve) {
                    ++unsupportedTransitionCount;
                }
            }
            for (const auto& clipId : track->clipOrder) {
                if (const auto* clip = store.clip(clipId)) {
                    importedDuration = qMax(importedDuration, clip->timelineRange.end());
                }
            }
        }
    }
    if (transitionCount > 0 && unsupportedTransitionCount > 0) {
        warnings.push_back(QStringLiteral(
                               "%1 transition(s) are preserved as timeline metadata; %2 complex transition(s) still await dedicated render application")
                               .arg(transitionCount)
                               .arg(unsupportedTransitionCount));
    }
    QString message = otioMenuText(QStringLiteral("dialog.import_otio.success"), QStringLiteral("OTIOを読み込みました。\n\nシーケンス: %1\nトラック: %2\nクリップ: %3"))
        .arg(sequence ? sequence->name : QStringLiteral("(unknown)"))
        .arg(trackCount)
        .arg(clipCount);
    if (!warnings.isEmpty()) {
        message += otioMenuText(QStringLiteral("dialog.warning.prefix"), QStringLiteral("\n\n警告:\n")) + warnings.join(QStringLiteral("\n"));
    }
    const auto choice = QMessageBox::question(
        parent, QStringLiteral("OpenTimelineIO"),
        message + otioMenuText(QStringLiteral("dialog.new_composition.confirm"), QStringLiteral("\n\n新しいCompositionを作成しますか？\n既存Compositionは変更されません。")),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (choice != QMessageBox::Yes || !sequence) return;

    ArtifactCompositionInitParams params;
    params.setCompositionName(UniString(sequence->name.isEmpty()
        ? QStringLiteral("OTIO Import") : sequence->name));
    params.setFrameRate(sequence->timeBase.fps());
    params.setDurationFrames(qMax<qint64>(1, importedDuration));
    auto* service = ArtifactProjectService::instance();
    if (!service) return;
    service->createComposition(params);
    const auto composition = service->currentComposition().lock();
    if (!composition) {
        QMessageBox::warning(parent, QStringLiteral("OpenTimelineIO"),
                             otioMenuText(QStringLiteral("dialog.export.no_composition"), QStringLiteral("Import用Compositionを作成できませんでした。")));
        return;
    }

    int importedCount = 0;
    ArtifactLayerFactory layerFactory;
    for (const auto& trackId : sequence->trackOrder) {
        const auto* track = store.track(trackId);
        if (!track) continue;
        for (const auto& clipId : track->clipOrder) {
            const auto* clip = store.clip(clipId);
            const auto* source = clip ? store.source(clip->sourceId) : nullptr;
            if (!clip || !source) continue;
            const QString uri = source->uri;
            const QString path = uri.startsWith(QStringLiteral("file:///"))
                ? QUrl(uri).toLocalFile() : uri;
            const QString name = clip->name.isEmpty() ? source->displayName : clip->name;
            ArtifactAbstractLayerPtr layer;
            const QString suffix = QFileInfo(path).suffix().toLower();
            const bool isPlaceholder = uri.startsWith(QStringLiteral("artifact://"));
            if (isPlaceholder) {
                ArtifactNullLayerInitParams layerParams(name);
                layer = layerFactory.createNewLayer(layerParams);
                warnings.push_back(QStringLiteral("Created placeholder layer for unavailable source: %1")
                                       .arg(name));
            } else if (track->kind == ArtifactCore::NLE::TrackKind::Audio) {
                ArtifactAudioInitParams layerParams(name);
                layerParams.setAudioPath(path);
                layer = layerFactory.createNewLayer(layerParams);
            } else if (suffix == QStringLiteral("svg")) {
                ArtifactSvgInitParams layerParams(name);
                layerParams.setSvgPath(path);
                layer = layerFactory.createNewLayer(layerParams);
            } else if (QStringList{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                  QStringLiteral("exr"), QStringLiteral("tif"), QStringLiteral("tiff"),
                                  QStringLiteral("webp")}.contains(suffix)) {
                ArtifactImageInitParams layerParams(name);
                layerParams.setImagePath(path);
                layer = layerFactory.createNewLayer(layerParams);
            } else {
                ArtifactVideoInitParams layerParams(name);
                layerParams.setVideoPath(path);
                layer = layerFactory.createNewLayer(layerParams);
            }
            if (!layer) {
                warnings.push_back(QStringLiteral("Failed to create imported layer: %1").arg(name));
                continue;
            }
            layer->setInPoint(FramePosition(clip->timelineRange.start()));
            layer->setOutPoint(FramePosition(clip->timelineRange.end()));
            layer->setVisible(clip->enabled);
            composition->appendLayerTop(layer);
            ++importedCount;
        }
    }
    for (const auto& trackId : sequence->trackOrder) {
        const auto* track = store.track(trackId);
        if (!track) continue;
        for (const auto& transitionId : track->transitions) {
            const auto* transition = store.transition(transitionId);
            const auto* leftClip = transition ? store.clip(transition->leftClipId) : nullptr;
            const auto* rightClip = transition ? store.clip(transition->rightClipId) : nullptr;
            if (!transition || !leftClip || !rightClip) continue;
            CompositionTimelineTransition importedTransition;
            switch (transition->kind) {
            case ArtifactCore::NLE::TransitionKind::Cut: importedTransition.kind = QStringLiteral("Cut"); break;
            case ArtifactCore::NLE::TransitionKind::Crossfade: importedTransition.kind = QStringLiteral("Crossfade"); break;
            case ArtifactCore::NLE::TransitionKind::Dissolve: importedTransition.kind = QStringLiteral("Dissolve"); break;
            case ArtifactCore::NLE::TransitionKind::Wipe: importedTransition.kind = QStringLiteral("Wipe"); break;
            case ArtifactCore::NLE::TransitionKind::Slide: importedTransition.kind = QStringLiteral("Slide"); break;
            case ArtifactCore::NLE::TransitionKind::Zoom: importedTransition.kind = QStringLiteral("Zoom"); break;
            case ArtifactCore::NLE::TransitionKind::GlitchDisplace: importedTransition.kind = QStringLiteral("GlitchDisplace"); break;
            case ArtifactCore::NLE::TransitionKind::Spin: importedTransition.kind = QStringLiteral("Spin"); break;
            case ArtifactCore::NLE::TransitionKind::LinearWipe: importedTransition.kind = QStringLiteral("LinearWipe"); break;
            case ArtifactCore::NLE::TransitionKind::RadialWipe: importedTransition.kind = QStringLiteral("RadialWipe"); break;
            case ArtifactCore::NLE::TransitionKind::Flip: importedTransition.kind = QStringLiteral("Flip"); break;
            case ArtifactCore::NLE::TransitionKind::Cube: importedTransition.kind = QStringLiteral("Cube"); break;
            case ArtifactCore::NLE::TransitionKind::Doors: importedTransition.kind = QStringLiteral("Doors"); break;
            case ArtifactCore::NLE::TransitionKind::LightLeak: importedTransition.kind = QStringLiteral("LightLeak"); break;
            case ArtifactCore::NLE::TransitionKind::GradientWipe: importedTransition.kind = QStringLiteral("GradientWipe"); break;
            case ArtifactCore::NLE::TransitionKind::IrisWipe: importedTransition.kind = QStringLiteral("IrisWipe"); break;
            case ArtifactCore::NLE::TransitionKind::BlockDissolve: importedTransition.kind = QStringLiteral("BlockDissolve"); break;
            }
            importedTransition.leftClipName = leftClip->name;
            importedTransition.rightClipName = rightClip->name;
            importedTransition.range = transition->range;
            importedTransition.enabled = transition->enabled;
            composition->addTimelineTransition(importedTransition);
        }
    }
    message += otioMenuText(QStringLiteral("dialog.new_composition.success"), QStringLiteral("\n\n新規Compositionを作成しました。レイヤー: %1")).arg(importedCount);
    if (!warnings.isEmpty()) message += otioMenuText(QStringLiteral("dialog.warning.prefix"), QStringLiteral("\n\n警告:\n")) + warnings.join(QStringLiteral("\n"));
    QMessageBox::information(parent, QStringLiteral("OpenTimelineIO"), message);
}

void exportCurrentCompositionOtioFile(QWidget* parent)
{
    if (!parent) return;
    auto* service = ArtifactProjectService::instance();
    if (!service || !service->hasProject()) {
        QMessageBox::warning(parent, QStringLiteral("OpenTimelineIO"), otioMenuText(QStringLiteral("dialog.export.no_project_open"), QStringLiteral("プロジェクトが開かれていません。")));
        return;
    }
    const auto composition = service->currentComposition().lock();
    if (!composition) {
        QMessageBox::warning(parent, QStringLiteral("OpenTimelineIO"), otioMenuText(QStringLiteral("dialog.export.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    const QString filePath = QFileDialog::getSaveFileName(
        parent, otioMenuText(QStringLiteral("menu.file.export_otio_title"), QStringLiteral("OpenTimelineIOを書き出す")), QStringLiteral("composition.otio"),
        QStringLiteral("OpenTimelineIO (*.otio);;All Files (*.*)"));
    if (filePath.isEmpty()) return;
    QVector<QString> warnings;
    if (!exportCompositionToOtioFile(*composition, filePath, &warnings)) {
        QMessageBox::warning(parent, QStringLiteral("OpenTimelineIO"),
                             otioMenuText(QStringLiteral("dialog.export_otio.failed"), QStringLiteral("OTIOを書き出せませんでした。\n%1")).arg(warnings.join(QStringLiteral("\n"))));
        return;
    }
    QString message = otioMenuText(QStringLiteral("dialog.export_otio.success"), QStringLiteral("OTIOを書き出しました。\n%1")).arg(filePath);
    if (!warnings.isEmpty()) message += otioMenuText(QStringLiteral("dialog.warning.prefix"), QStringLiteral("\n\n警告:\n")) + warnings.join(QStringLiteral("\n"));
    QMessageBox::information(parent, QStringLiteral("OpenTimelineIO"), message);
}

} // namespace Artifact
