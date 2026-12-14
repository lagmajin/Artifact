module;
#include <QListWidget>
#include <QPushButton>
#include <QLabel>
#include <QProgressBar>
#include <QVBoxLayout>
#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QLineEdit>
#include <QStringList>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QFileDialog>
#include <QFile>
#include <QTextStream>
#include <QDateTime>
#include <QElapsedTimer>
#include <QStandardPaths>
#include <QDir>
#include <QFileInfo>
#include <QByteArray>
#include <QVariantMap>
#include <QListWidgetItem>
#include <QAbstractItemView>
#include <QSignalBlocker>
#include <QShortcut>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QFocusEvent>
#include <QDropEvent>
#include <QInputDialog>
#include <QMessageBox>
#include <QSplitter>
#include <QScrollArea>
#include <QGroupBox>
#include <QApplication>
#include <QMenu>
#include <QClipboard>
#include <QFont>
#include <QFontDatabase>
#include <QDesktopServices>
#include <QUrl>
#include <QToolButton>
#include <QDialog>
#include <QFrame>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
#include <wobjectimpl.h>

#include <iostream>
#include <vector>
#include <algorithm>
#include <cmath>
#include <memory>

module Artifact.Widgets.Render.QueueManager;

import File.TypeDetector;
import Widgets.Utils.CSS;
import Artifact.Widgets.RenderQueuePresentation;
import Artifact.Event.Effects.Types;
import Event.Bus;
import Artifact.Render.Queue.Service;
import Artifact.Render.Queue.Presets;
import Artifact.Service.Project;
import Artifact.Widget.Dialog.RenderOutputSetting;
import Artifact.Widgets.RenderQueuePresetSelector;
import Core.FastSettingsStore;
import Utils.Path;
import Utils.ExplorerUtils;
import Settings.Accessibility;
import Translation.Manager;

namespace Artifact
{
 using namespace ArtifactCore;
 using namespace detail;

W_OBJECT_IMPL(RenderQueueManagerWidget)

 static QString rqText(const QString& key, const QString& fallback) {
   return TranslationManager::instance().tr(QStringLiteral("render_queue.") + key, fallback);
 }

 class RenderQueueManagerWidget::Impl
 {
 public:
  struct JobEntry {
    QString name;
    QString status;
    QString errorMessage;
    int progress = 0;
    QString encoderBackend;
    QString renderBackend;
    QString outputPath;
  };

  ArtifactRenderQueueService* service = nullptr;
  QList<JobEntry> jobs;
  QVector<int> visibleToSource;
  ArtifactCore::EventBus eventBus_ = ArtifactCore::globalEventBus();
  std::vector<ArtifactCore::EventBus::Subscription> eventBusSubscriptions_;

  RenderQueueSearchEdit* searchEdit = nullptr;
  QString searchQuery;
  QComboBox* filterCombo = nullptr;
  QComboBox* presetCombo = nullptr;
  QPushButton* savePresetButton = nullptr;
  QPushButton* loadPresetButton = nullptr;
  QPushButton* deletePresetButton = nullptr;
  RenderQueueListWidget* jobListWidget = nullptr;
  QPushButton* addButton = nullptr;
  QToolButton* duplicateButton = nullptr;
  QToolButton* moveUpButton = nullptr;
  QToolButton* moveDownButton = nullptr;
  QPushButton* removeButton = nullptr;
  RenderQueueActionButton* clearButton = nullptr;
  QPushButton* startButton = nullptr;
  RenderQueueActionButton* pauseButton = nullptr;
  RenderQueueActionButton* cancelButton = nullptr;
  QPushButton* rerunSelectedButton = nullptr;
  RenderQueueActionButton* rerunDoneFailedButton = nullptr;
  QProgressBar* totalProgressBar = nullptr;
  QLabel* summaryLabel = nullptr;
  QLabel* statusLabel = nullptr;
  QLabel* runningCountLabel = nullptr;
  QLabel* queueStateLabel = nullptr;
  QLabel* filterAllLabel = nullptr;
  QLabel* filterRunningLabel = nullptr;
  QLabel* filterQueuedLabel = nullptr;
  QLabel* filterCompletedLabel = nullptr;
  QLabel* filterFailedLabel = nullptr;
  QLabel* filterAllCountLabel = nullptr;
  QLabel* filterRunningCountLabel = nullptr;
  QLabel* filterQueuedCountLabel = nullptr;
  QLabel* filterCompletedCountLabel = nullptr;
  QLabel* filterFailedCountLabel = nullptr;
  QLabel* inspectorJobLabel = nullptr;
   QLabel* preflightBadge = nullptr;
   QLabel* previewSummaryLabel = nullptr;
  QListWidget* historyListWidget = nullptr;
  QPushButton* clearHistoryButton = nullptr;
  QPushButton* exportHistoryButton = nullptr;
  QPushButton* applySettingsToSelectionButton = nullptr;
   QLabel* previewLabel = nullptr;
  QComboBox* progressLogStepCombo = nullptr;
  RenderQueuePathEdit* outputPathEdit = nullptr;
  RenderQueueActionButton* outputBrowseButton = nullptr;
  QLabel* outputSettingsSummaryLabel = nullptr;
  QPushButton* outputSettingsButton = nullptr;
  QLabel* errorLabel = nullptr;
  RenderQueueIntSpinBox* startFrameSpin = nullptr;
  RenderQueueIntSpinBox* endFrameSpin = nullptr;
  RenderQueueDoubleSpinBox* overlayXSpin = nullptr;
  RenderQueueDoubleSpinBox* overlayYSpin = nullptr;
  RenderQueueDoubleSpinBox* overlayScaleSpin = nullptr;
  RenderQueueDoubleSpinBox* overlayRotationSpin = nullptr;
  QCheckBox* excludeAdjustmentLayersCheck = nullptr;
  QCheckBox* excludeGuideLayersCheck = nullptr;
  QCheckBox* splitPassesCheck = nullptr;
  QComboBox* resolutionPresetCombo = nullptr;
  QComboBox* frameRangeModeCombo = nullptr;
  RenderQueueIntSpinBox* selectedRangeStartSpin = nullptr;
  RenderQueueIntSpinBox* selectedRangeEndSpin = nullptr;
  QPushButton* addSelectedRangeButton = nullptr;
  QPushButton* clearSelectedRangesButton = nullptr;
  QLabel* selectedRangesSummaryLabel = nullptr;
  QComboBox* regionModeCombo = nullptr;
  QComboBox* layerFilterModeCombo = nullptr;
  QPushButton* configurePassesButton = nullptr;
  QPushButton* useSelectedLayersButton = nullptr;
  QPushButton* excludeSelectedLayersButton = nullptr;
  QPushButton* clearWhitelistButton = nullptr;
  QPushButton* clearBlacklistButton = nullptr;
  QLabel* layerFilterSummaryLabel = nullptr;
  RenderQueueIntSpinBox* cropXSpin = nullptr;
  RenderQueueIntSpinBox* cropYSpin = nullptr;
  RenderQueueIntSpinBox* cropWSpin = nullptr;
  RenderQueueIntSpinBox* cropHSpin = nullptr;
  std::unique_ptr<ArtifactCore::FastSettingsStore> historyStore_;
  std::unique_ptr<ArtifactCore::FastSettingsStore> presetStore_;
  bool syncingTransformControls = false;
  bool syncingJobDetails = false;
  bool syncingPresetCombo = false;
  std::map<int, int> lastProgressBucketByJob;
  std::map<int, qint64> progressStartedAtMsByJob;
  QElapsedTimer progressClock_;
  int progressLogStepPercent = 25;
  QFont fixedFont_ = QFontDatabase::systemFont(QFontDatabase::FixedFont);

  Impl() {
    fixedFont_.setPointSize(10);
    progressClock_.start();
    service = ArtifactRenderQueueService::instance();
    const QString appDataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!appDataDir.isEmpty()) {
      QDir dir(appDataDir);
      if (!dir.exists()) dir.mkpath(".");
      historyStore_ = std::make_unique<ArtifactCore::FastSettingsStore>(dir.filePath("render_queue_history.cbor"));
      presetStore_ = std::make_unique<ArtifactCore::FastSettingsStore>(dir.filePath("render_queue_presets.cbor"));
    }
  }

  ~Impl() {
    saveHistory();
  }

  static QString normalizeStatus(const QString& status) {
    const QString s = status.trimmed().toLower();
    if (s == "rendering" || s == "running") return "Rendering";
    if (s == "completed" || s == "done") return "Completed";
    if (s == "failed" || s == "error") return "Failed";
    if (s == "paused") return "Paused";
    if (s == "canceled" || s == "cancelled") return "Canceled";
    return "Pending";
  }

  void logUiEvent(const QString& event, bool alsoHistory = true) {
    if (statusLabel) statusLabel->setText(QString("[%1] [UI] %2").arg(QDateTime::currentDateTime().toString("HH:mm:ss"), event));
    if (alsoHistory) addHistoryEntry(QString("[UI] %1").arg(event));
  }

  QString jobHistoryMetadata(int sourceIndex) const {
    if (!service || sourceIndex < 0 || sourceIndex >= service->jobCount()) {
      return QString();
    }
    int startFrame = 0;
    int endFrame = 0;
    service->jobFrameRangeAt(sourceIndex, &startFrame, &endFrame);
    const QString jobId = QStringLiteral("render-queue-%1-%2")
                              .arg(service->jobCompositionIdAt(sourceIndex).toString())
                              .arg(startFrame);
    const QString error = service->jobErrorMessageAt(sourceIndex).trimmed();
    const QString stage = error.isEmpty()
                              ? QStringLiteral("none")
                              : (error.contains(QStringLiteral("encode"), Qt::CaseInsensitive)
                                     ? QStringLiteral("encode")
                                     : error.contains(QStringLiteral("read"), Qt::CaseInsensitive)
                                           ? QStringLiteral("readback")
                                           : QStringLiteral("render"));
    return QStringLiteral("jobId=%1 frames=[%2,%3) failureStage=%4 action=Retry Job")
        .arg(jobId).arg(startFrame).arg(endFrame).arg(stage);
  }

  void logServiceEvent(const QString& event, int sourceIndex = -1, bool alsoHistory = true) {
    QString msg = event;
    if (service && sourceIndex >= 0 && sourceIndex < service->jobCount()) {
        msg += QString(" (%1)").arg(service->jobCompositionNameAt(sourceIndex));
    }
    if (statusLabel) statusLabel->setText(QString("[%1] [Service] %2").arg(QDateTime::currentDateTime().toString("HH:mm:ss"), msg));
    if (alsoHistory) addHistoryEntry(QString("[Service] %1%2").arg(msg)
                                         .arg(sourceIndex >= 0
                                                  ? QStringLiteral(" | %1").arg(jobHistoryMetadata(sourceIndex))
                                                  : QString()),
                                     sourceIndex);
  }

  void addHistoryEntry(const QString& message, int sourceIndex = -1) {
    if (!historyListWidget) return;
    auto* item = new QListWidgetItem(
        QString("[%1] %2").arg(QDateTime::currentDateTime().toString("HH:mm:ss"), message));
    item->setData(Qt::UserRole, sourceIndex);
    historyListWidget->addItem(item);
    while (historyListWidget->count() > 300) delete historyListWidget->takeItem(0);
    historyListWidget->scrollToBottom();
    saveHistory();
  }

  void saveHistory() const {
    if (!historyListWidget || !historyStore_) return;
    QStringList lines;
    for (int i = 0; i < historyListWidget->count(); ++i) lines << historyListWidget->item(i)->text();
    historyStore_->setValue("historyLines", lines);
    historyStore_->sync();
  }

  void loadHistory() {
    if (!historyListWidget || !historyStore_) return;
    const QStringList lines = historyStore_->value("historyLines").toStringList();
    for (const auto& line : lines) historyListWidget->addItem(line);
    historyListWidget->scrollToBottom();
  }

  int selectedSourceIndex() const {
    if (!jobListWidget) return -1;
    auto* item = jobListWidget->currentItem();
    return item ? item->data(Qt::UserRole).toInt() : -1;
  }

  void syncJobsFromService() {
    if (!service) return;
    const int selectedSource = selectedSourceIndex();
    for (auto it = progressStartedAtMsByJob.begin();
         it != progressStartedAtMsByJob.end();) {
      if (it->first < 0 || it->first >= service->jobCount()) {
        it = progressStartedAtMsByJob.erase(it);
      } else {
        ++it;
      }
    }
    jobs.clear();
    for (int i = 0; i < service->jobCount(); ++i) {
      JobEntry e;
      e.name = service->jobNameAt(i);
      e.status = service->jobStatusAt(i);
      e.progress = service->jobProgressAt(i);
      e.errorMessage = service->jobErrorMessageAt(i);
      if (e.errorMessage.trimmed().isEmpty()) {
        const auto preflight = service->preflightRenderQueueAt(i);
        if (preflight.hasErrors()) {
          const QStringList details =
              ArtifactRenderQueueService::formatPreflightDetails(preflight);
          e.errorMessage = details.isEmpty()
              ? QStringLiteral("Render job preflight failed")
              : details.first();
        }
      }
      e.encoderBackend = service->jobEncoderBackendAt(i);
      e.renderBackend = service->jobRenderBackendAt(i);
      e.outputPath = service->jobOutputPathAt(i);
      jobs.append(e);
    }
    updateJobList();
    if (jobListWidget && selectedSource >= 0) {
      for (int row = 0; row < jobListWidget->count(); ++row) {
        if (jobListWidget->item(row)->data(Qt::UserRole).toInt() == selectedSource) {
          jobListWidget->setCurrentRow(row);
          break;
        }
      }
    }
    updateSummary();
  }

  void postQueueChanged(const QString& reason = QString()) {
    eventBus_.post<RenderQueueChangedEvent>(RenderQueueChangedEvent{
        service ? service->jobCount() : 0,
        selectedSourceIndex(),
        reason
    });
    (void)eventBus_.drain();
  }

  void postHistoryMessage(const QString& message, int sourceIndex = -1, bool alsoHistory = true) {
    eventBus_.post<RenderQueueLogEvent>(RenderQueueLogEvent{message, sourceIndex, alsoHistory});
    (void)eventBus_.drain();
  }


  struct JobLineData {
    QString line;
    QColor textColor;
    QString tooltip;
  };

  static QString shortBackendLabel(const QString& backend)
  {
    const QString value = backend.trimmed().toLower();
    if (value.isEmpty() || value == QStringLiteral("auto")) return QStringLiteral("auto");
    if (value == QStringLiteral("pipe-hw")) return QStringLiteral("hw");
    if (value == QStringLiteral("pipe-vulkan")) return QStringLiteral("vk");
    if (value == QStringLiteral("native")) return QStringLiteral("native");
    if (value == QStringLiteral("gpu") || value.startsWith(QStringLiteral("gpu:"))) return QStringLiteral("gpu");
    if (value == QStringLiteral("external-cycles")) return QStringLiteral("cycles");
    if (value == QStringLiteral("external")) return QStringLiteral("ext");
    return value.left(8);
  }

  JobLineData buildJobLineData(int i) const {
    const auto& job = jobs[i];
    QString statusTag = "WAIT";
    QColor textColor(160, 160, 160);
    QString status = normalizeStatus(job.status);
    const auto& theme = ArtifactCore::currentDCCTheme();
    const QColor accent(theme.accentColor);
    const QColor selection(theme.selectionColor);
    const QColor border(theme.borderColor);

    if (status == "Rendering") {
      statusTag = "RUN";
      textColor = accent;
    } else if (status == "Completed") {
      statusTag = "DONE";
      textColor = selection.lighter(130);
    } else if (status == "Failed") {
      statusTag = "ERROR";
      textColor = border.lighter(160);
    } else if (status == "Paused") {
      textColor = QColor(theme.textColor).darker(110);
    }

    const QString outputPath = job.outputPath.trimmed();
    const QString outputName = outputPath.isEmpty()
        ? QStringLiteral("output")
        : QFileInfo(outputPath).fileName();
    const QString progressText = status == QStringLiteral("Rendering")
        ? rqText(QStringLiteral("progress_rendering"), QStringLiteral("Rendering  •  %1%"))
        : rqText(QStringLiteral("progress"), QStringLiteral("Progress  •  %1%"));
    QString line = QStringLiteral("%1  #%2  %3\n%4\n%5")
      .arg(statusTag)
      .arg(i + 1, 2, 10, QChar('0'))
      .arg(job.name.left(42))
      .arg(QStringLiteral("Output  •  %1").arg(outputName))
      .arg(progressText.arg(job.progress));
    QString lineSuffix = QStringLiteral("  |  enc:%1  |  render:%2")
        .arg(shortBackendLabel(job.encoderBackend))
        .arg(shortBackendLabel(job.renderBackend));
    line += lineSuffix;
    QString tooltip = QString("Output: %1\nEncode: %2\nRender: %3")
        .arg(outputPath.isEmpty() ? QStringLiteral("(auto)") : outputPath)
        .arg(job.encoderBackend.isEmpty() ? QStringLiteral("auto") : job.encoderBackend)
        .arg(job.renderBackend.isEmpty() ? QStringLiteral("auto") : job.renderBackend);
    if (!job.errorMessage.isEmpty()) {
      tooltip += QString("\nError: %1").arg(job.errorMessage);
    }
    return {line, textColor, tooltip};
  }

  // Updates a single list item in-place without rebuilding the whole list.
  // Falls back to full rebuild only when list/job count mismatch is detected.
  void updateJobItemAtIndex(int index) {
    if (!jobListWidget) return;
    if (index < 0 || index >= static_cast<int>(jobs.size())
        || jobListWidget->count() != static_cast<int>(jobs.size())) {
      updateJobList();
      return;
    }
    auto* item = jobListWidget->item(index);
    if (!item) {
      updateJobList();
      return;
    }
    const auto data = buildJobLineData(index);
    item->setToolTip(data.tooltip);
    if (auto* card = static_cast<RenderQueueJobCard*>(jobListWidget->itemWidget(item))) {
      const auto& job = jobs[index];
      card->setJob(normalizeStatus(job.status), job.name,
                   QFileInfo(job.outputPath).fileName(),
                   QStringLiteral("enc:%1  |  render:%2")
                       .arg(shortBackendLabel(job.encoderBackend))
                       .arg(shortBackendLabel(job.renderBackend)),
                   job.errorMessage,
                   job.progress, data.textColor);
    } else {
      item->setText(data.line);
      item->setForeground(data.textColor);
    }
    updateSummary();
  }

  void updateJobList() {
    if (!jobListWidget) return;
    QSignalBlocker blocker(jobListWidget);
    jobListWidget->clear();
    visibleToSource.clear();

    const QString query = searchQuery.trimmed().toLower();
    for (int i = 0; i < jobs.size(); ++i) {
      const auto& job = jobs[i];
      if (!query.isEmpty()
          && !job.name.toLower().contains(query)
          && !job.outputPath.toLower().contains(query)
          && !normalizeStatus(job.status).toLower().contains(query)
          && !job.encoderBackend.toLower().contains(query)
          && !job.renderBackend.toLower().contains(query)) {
        continue;
      }
      const auto data = buildJobLineData(i);
      auto* item = new QListWidgetItem();
      item->setData(Qt::UserRole, i);
      item->setToolTip(data.tooltip);
      jobListWidget->addItem(item);
      auto* card = new RenderQueueJobCard(jobListWidget);
      card->selected = [this, item]() {
        if (!jobListWidget) return;
        jobListWidget->setCurrentItem(item);
        item->setSelected(true);
      };
      card->setJob(normalizeStatus(job.status), job.name,
                   QFileInfo(job.outputPath).fileName(),
                   QStringLiteral("enc:%1  |  render:%2")
                       .arg(shortBackendLabel(job.encoderBackend))
                       .arg(shortBackendLabel(job.renderBackend)),
                   job.errorMessage,
                   job.progress, data.textColor);
      // Compact, scanable rows: keep the queue from becoming a card stack.
      item->setSizeHint(QSize(0, 68));
      jobListWidget->setItemWidget(item, card);
      visibleToSource.push_back(i);
    }
    updateSummary();
  }

  void updateSummary() {
    if (!summaryLabel) return;
    int done = 0, failed = 0, running = 0, pending = 0;
    int totalProgress = 0;
    for (int index = 0; index < jobs.size(); ++index) {
        const auto& j = jobs[index];
        const bool preflightFailed = service && index < service->jobCount() &&
            service->preflightRenderQueueAt(index).hasErrors();
        const bool needsAttention = !j.errorMessage.trimmed().isEmpty() || preflightFailed;
        const QString s = normalizeStatus(j.status);
        if (needsAttention || s == "Failed") failed++;
        else if (s == "Completed") done++;
        else if (s == "Rendering") running++;
        else if (s == "Pending" || s == "Paused") pending++;
        totalProgress += std::clamp(j.progress, 0, 100);
    }
    QString preflightText;
    double etaSeconds = 0.0;
    bool hasEta = false;
    const qint64 nowMs = progressClock_.elapsed();
    for (int index = 0; index < jobs.size(); ++index) {
      const auto& job = jobs[index];
      if (normalizeStatus(job.status) != QStringLiteral("Rendering") ||
          job.progress <= 0) {
        continue;
      }
      const auto started = progressStartedAtMsByJob.find(index);
      if (started == progressStartedAtMsByJob.end()) continue;
      const qint64 elapsedMs = nowMs - started->second;
      if (elapsedMs < 1000) continue;
      const double rate = static_cast<double>(job.progress) /
                          (static_cast<double>(elapsedMs) / 1000.0);
      if (rate <= 0.0) continue;
      etaSeconds += (100.0 - static_cast<double>(job.progress)) / rate;
      hasEta = true;
    }
    const QString etaText = hasEta
        ? QStringLiteral(" | ETA: ~%1s")
              .arg(static_cast<qint64>(std::llround(etaSeconds)))
        : (running > 0 ? QStringLiteral(" | ETA: calculating") : QString());
    QString farmText;
    if (service && service->farmEnabled()) {
      farmText = QStringLiteral(" | Farm: %1 workers")
                     .arg(service->farmWorkerCount());
      if (service->isFarmRpcServerRunning()) {
        farmText += QStringLiteral(" | RPC online");
      }
      if (service->farmAllowRemoteWorkers()) {
        farmText += QStringLiteral(" | remote workers allowed");
      }
    }
    const int selected = selectedSourceIndex();
    if (service && selected >= 0 && selected < service->jobCount()) {
      const auto preflight = service->preflightRenderQueueAt(selected);
      preflightText = QStringLiteral(" | Preflight: %1E/%2W")
          .arg(preflight.getErrorCount())
          .arg(preflight.getWarningCount());
    }
    summaryLabel->setText(QString("Jobs: %1 | Running: %2 | Queued: %3 | Done: %4 | Failed: %5%6")
                              .arg(jobs.size())
                              .arg(running)
                              .arg(pending)
                              .arg(done)
                              .arg(failed)
                              .arg(preflightText + etaText + farmText));
    if (runningCountLabel) {
      runningCountLabel->setText(QString("%1 RUNNING").arg(running));
      const auto& theme = ArtifactCore::currentDCCTheme();
      QPalette palette = runningCountLabel->palette();
      palette.setColor(QPalette::WindowText,
          running > 0 ? QColor(theme.accentColor).lighter(135)
                      : QColor(theme.textColor).darker(125));
      runningCountLabel->setPalette(palette);
    }
    if (queueStateLabel) {
      queueStateLabel->setText(running > 0
          ? rqText(QStringLiteral("queue_running"), QStringLiteral("Rendering %1 of %2 jobs")).arg(running).arg(jobs.size())
          : (jobs.isEmpty() ? rqText(QStringLiteral("queue_empty"), QStringLiteral("Queue is empty"))
                            : rqText(QStringLiteral("queue_ready"), QStringLiteral("Queue ready"))));
    }
    if (filterAllCountLabel) filterAllCountLabel->setText(QString::number(jobs.size()));
    if (filterRunningCountLabel) filterRunningCountLabel->setText(QString::number(running));
    if (filterQueuedCountLabel) filterQueuedCountLabel->setText(QString::number(pending));
    if (filterCompletedCountLabel) filterCompletedCountLabel->setText(QString::number(done));
    if (filterFailedCountLabel) filterFailedCountLabel->setText(QString::number(failed));
    if (totalProgressBar) {
      totalProgressBar->setRange(0, 100);
      totalProgressBar->setValue(jobs.isEmpty() ? 0 : totalProgress / jobs.size());
    }
    if (startButton) startButton->setEnabled(pending > 0 || running > 0);
    if (pauseButton) pauseButton->setEnabled(running > 0);
    if (cancelButton) cancelButton->setEnabled(running > 0);
    if (clearButton) clearButton->setEnabled(done > 0);
    if (rerunDoneFailedButton) rerunDoneFailedButton->setEnabled(done > 0 || failed > 0);
  }

  void handleJobSelected() {
    bool has = selectedSourceIndex() >= 0;
    if (removeButton) removeButton->setEnabled(has);
    if (duplicateButton) duplicateButton->setEnabled(has);
    if (applySettingsToSelectionButton) {
      int selectedCount = 0;
      if (jobListWidget) {
        for (int row = 0; row < jobListWidget->count(); ++row) {
          if (auto *item = jobListWidget->item(row); item && item->isSelected()) {
            ++selectedCount;
          }
        }
      }
      applySettingsToSelectionButton->setEnabled(has && selectedCount > 1);
    }
    if (outputSettingsButton) outputSettingsButton->setEnabled(has);
    if (jobListWidget) {
      for (int row = 0; row < jobListWidget->count(); ++row) {
        auto* item = jobListWidget->item(row);
        auto* card = static_cast<RenderQueueJobCard*>(jobListWidget->itemWidget(item));
        if (!card) continue;
        card->setAutoFillBackground(true);
        card->setBackgroundRole(QPalette::Window);
        QPalette palette = card->palette();
        palette.setColor(QPalette::Window,
            row == jobListWidget->currentRow()
                ? QColor(42, 49, 58)
                : QColor(33, 36, 41));
        card->setPalette(palette);
        card->refreshTextPalettes();
        card->setFrameShape(QFrame::NoFrame);
      }
    }
    updateSummary();
  }

  void syncDetailEditorsFromJob(int index) {
    syncingJobDetails = true;
    if (!service || index < 0 || index >= service->jobCount()) {
      if (inspectorJobLabel) inspectorJobLabel->setText(rqText(QStringLiteral("no_job"), QStringLiteral("No job selected")));
      if (preflightBadge) preflightBadge->setText(rqText(QStringLiteral("preflight_select"), QStringLiteral("PREFLIGHT  •  SELECT A JOB")));
      if (previewLabel) {
        previewLabel->clear();
        previewLabel->setText(rqText(QStringLiteral("select_preview"), QStringLiteral("Select a job to preview")));
      }
      if (previewSummaryLabel) previewSummaryLabel->clear();
      if (selectedRangesSummaryLabel) {
        selectedRangesSummaryLabel->setText(rqText(QStringLiteral("ranges_none"), QStringLiteral("Ranges: none")));
      }
      if (layerFilterSummaryLabel) {
        layerFilterSummaryLabel->setText(QStringLiteral(
            "Mode: All\nIncluded: none\nExcluded: none"));
      }
      if (selectedRangeStartSpin) selectedRangeStartSpin->setEnabled(false);
      if (selectedRangeEndSpin) selectedRangeEndSpin->setEnabled(false);
      if (addSelectedRangeButton) addSelectedRangeButton->setEnabled(false);
      if (clearSelectedRangesButton) clearSelectedRangesButton->setEnabled(false);
      if (configurePassesButton) {
        configurePassesButton->setText(QStringLiteral("Configure Passes…"));
        configurePassesButton->setEnabled(false);
      }
      syncingJobDetails = false;
      return;
    }
    if (inspectorJobLabel) {
      inspectorJobLabel->setText(service->jobNameAt(index));
    }

    const QSignalBlocker blockPath(outputPathEdit);
    const QSignalBlocker blockStart(startFrameSpin);
    const QSignalBlocker blockEnd(endFrameSpin);
    const QSignalBlocker blockX(overlayXSpin);
    const QSignalBlocker blockY(overlayYSpin);
    const QSignalBlocker blockScale(overlayScaleSpin);
    const QSignalBlocker blockRotation(overlayRotationSpin);
    const QSignalBlocker blockExclude(excludeAdjustmentLayersCheck);
    const QSignalBlocker blockGuide(excludeGuideLayersCheck);
    const QSignalBlocker blockSplit(splitPassesCheck);
    const QSignalBlocker blockResolution(resolutionPresetCombo);
    const QSignalBlocker blockFrameMode(frameRangeModeCombo);
    const QSignalBlocker blockSelectedRangeStart(selectedRangeStartSpin);
    const QSignalBlocker blockSelectedRangeEnd(selectedRangeEndSpin);
    const QSignalBlocker blockRegionMode(regionModeCombo);
    const QSignalBlocker blockLayerFilter(layerFilterModeCombo);
    const QSignalBlocker blockCropX(cropXSpin);
    const QSignalBlocker blockCropY(cropYSpin);
    const QSignalBlocker blockCropW(cropWSpin);
    const QSignalBlocker blockCropH(cropHSpin);

    if (outputPathEdit) outputPathEdit->setText(service->jobOutputPathAt(index));

    if (outputSettingsSummaryLabel) {
      QString outputFormat;
      QString codec;
      QString codecProfile;
      int width = 0;
      int height = 0;
      double fps = 0.0;
      int bitrateKbps = 0;
      service->jobOutputSettingsAt(index, &outputFormat, &codec, &codecProfile, &width, &height, &fps, &bitrateKbps);
      const QString renderBackend = service->jobRenderBackendAt(index);
      const QString encoderBackend = service->jobEncoderBackendAt(index);
      const bool audioEnabled = service->jobIntegratedRenderEnabledAt(index);
      const int audioSampleRate = service->jobAudioSampleRateAt(index);
      const QString audioRateText = audioSampleRate > 0
          ? QStringLiteral("%1kHz").arg(audioSampleRate / 1000)
          : QStringLiteral("source rate");
      const QString audioInfo = audioEnabled
          ? QStringLiteral(" | Audio: %1@%2kbps/%3/%4")
                .arg(service->jobAudioCodecAt(index))
                .arg(service->jobAudioBitrateKbpsAt(index))
                .arg(service->jobAudioChannelModeAt(index), audioRateText)
          : QStringLiteral(" | Audio: off");
      const auto preflight = service->preflightRenderQueueAt(index);
      if (previewSummaryLabel) {
        int previewStartFrame = 0;
        int previewEndFrame = 0;
        service->jobFrameRangeAt(index, &previewStartFrame, &previewEndFrame);
        const QVariantMap selective = service->jobSelectiveSettingsAt(index);
        const QVariantMap rangeLabels{{QStringLiteral("0"), QStringLiteral("Composition")},
                                      {QStringLiteral("1"), QStringLiteral("Work Area")},
                                      {QStringLiteral("2"), QStringLiteral("Custom")},
                                      {QStringLiteral("3"), QStringLiteral("Selected Frames")},
                                      {QStringLiteral("4"), QStringLiteral("Current Frame")}};
        const QVariantMap regionLabels{{QStringLiteral("0"), QStringLiteral("Full")},
                                       {QStringLiteral("1"), QStringLiteral("Region of Interest")},
                                       {QStringLiteral("2"), QStringLiteral("Custom Crop")}};
        const QVariantMap filterLabels{{QStringLiteral("0"), QStringLiteral("All Layers")},
                                       {QStringLiteral("1"), QStringLiteral("Selected Layers")},
                                       {QStringLiteral("2"), QStringLiteral("Solo Layers")},
                                       {QStringLiteral("3"), QStringLiteral("Visible Layers")},
                                       {QStringLiteral("4"), QStringLiteral("Custom Layers")}};
        const QVariantMap resolutionLabels{{QStringLiteral("0"), QStringLiteral("Custom")},
                                           {QStringLiteral("1"), QStringLiteral("Composition")},
                                           {QStringLiteral("2"), QStringLiteral("Half")},
                                           {QStringLiteral("3"), QStringLiteral("Third")},
                                           {QStringLiteral("4"), QStringLiteral("Quarter")}};
        const auto lookup = [](const QVariantMap& labels, int value,
                               const QString& fallback) {
          return labels.value(QString::number(value), fallback).toString();
        };
        QString selectiveSummary = QStringLiteral("Range: %1 | Region: %2 | Layers: %3 | Resolution: %4")
            .arg(lookup(rangeLabels, selective.value(QStringLiteral("frameRangeMode")).toInt(), QStringLiteral("Composition")))
            .arg(lookup(regionLabels, selective.value(QStringLiteral("regionMode")).toInt(), QStringLiteral("Full")))
            .arg(lookup(filterLabels, selective.value(QStringLiteral("layerFilterMode")).toInt(), QStringLiteral("All Layers")))
            .arg(lookup(resolutionLabels, selective.value(QStringLiteral("resolutionPreset")).toInt(), QStringLiteral("Composition")));
        if (selective.value(QStringLiteral("frameRangeMode")).toInt() == 3) {
          const int selectedRangeCount = selective.value(
              QStringLiteral("selectedFrameRanges")).toList().size();
          selectiveSummary += QStringLiteral(" | Selected ranges: %1")
              .arg(selectedRangeCount);
        }
        const bool excludeAdjustmentLayers = selective.value(
            QStringLiteral("excludeAdjustmentLayers")).toBool();
        const bool excludeGuideLayers = selective.value(
            QStringLiteral("excludeGuideLayers")).toBool();
        const bool splitPasses = selective.value(
            QStringLiteral("splitPasses")).toBool();
        if (excludeAdjustmentLayers || excludeGuideLayers || splitPasses) {
          selectiveSummary += QStringLiteral(" | %1%2%3")
              .arg(excludeAdjustmentLayers ? QStringLiteral("No Adjustments") : QString())
              .arg(excludeGuideLayers
                       ? ((excludeAdjustmentLayers) ? QStringLiteral(", No Guides")
                                                     : QStringLiteral("No Guides"))
                       : QString())
              .arg(splitPasses
                       ? ((excludeAdjustmentLayers || excludeGuideLayers)
                              ? QStringLiteral(", Split Passes")
                                                   : QStringLiteral("Split Passes"))
                       : QString());
        }
        if (splitPasses) {
          QStringList passNames;
          for (const auto& rawPass : selective.value(
                   QStringLiteral("renderPasses")).toList()) {
            const QVariantMap pass = rawPass.toMap();
            if (pass.value(QStringLiteral("enabled"), true).toBool()) {
              const QString name = pass.value(QStringLiteral("name")).toString().trimmed();
              if (!name.isEmpty()) {
                passNames.append(name);
              }
            }
          }
          if (!passNames.isEmpty()) {
            selectiveSummary += QStringLiteral(" | Passes: %1")
                .arg(passNames.join(QStringLiteral(", ")));
          }
        }
        const int whitelistCount = selective.value(
            QStringLiteral("layerWhitelist")).toStringList().size();
        const int blacklistCount = selective.value(
            QStringLiteral("layerBlacklist")).toStringList().size();
        if (whitelistCount > 0 || blacklistCount > 0) {
          selectiveSummary += QStringLiteral(" | Layer IDs: %1 included / %2 excluded")
              .arg(whitelistCount)
              .arg(blacklistCount);
        }
        if (selective.value(QStringLiteral("regionMode")).toInt() != 0) {
          selectiveSummary += QStringLiteral(" | Crop: %1,%2 %3×%4")
              .arg(selective.value(QStringLiteral("cropX")).toDouble(), 0, 'f', 1)
              .arg(selective.value(QStringLiteral("cropY")).toDouble(), 0, 'f', 1)
              .arg(selective.value(QStringLiteral("cropW")).toDouble(), 0, 'f', 1)
              .arg(selective.value(QStringLiteral("cropH")).toDouble(), 0, 'f', 1);
        }
        previewSummaryLabel->setText(
            QStringLiteral("Format: %1 (%2)\nResolution: %3 × %4\nFrame Rate: %5 FPS\nFrames: %6 – %7\n%8")
                .arg(outputFormat.isEmpty() ? QStringLiteral("MP4") : outputFormat)
                .arg(codec.isEmpty() ? QStringLiteral("H.264") : codec)
                .arg(width > 0 ? QString::number(width) : QStringLiteral("Auto"))
                .arg(height > 0 ? QString::number(height) : QStringLiteral("Auto"))
                .arg(fps > 0.0 ? QString::number(fps, 'f', 2) : QStringLiteral("Auto"))
                .arg(previewStartFrame)
                .arg(previewEndFrame)
                .arg(selectiveSummary));
      }
      outputSettingsSummaryLabel->setText(
          QString("Format: %1 | Codec: %2%3\nBackends: Encode %4  •  Render %5%6\nPreflight: %7 errors  •  %8 warnings")
              .arg(outputFormat.isEmpty() ? QStringLiteral("MP4") : outputFormat)
              .arg(codec.isEmpty() ? QStringLiteral("H.264") : codec)
              .arg(codecProfile.trimmed().isEmpty() ? QString() : QStringLiteral(" (%1)").arg(codecProfile))
              .arg(encoderBackend)
              .arg(renderBackend)
              .arg(audioInfo)
              .arg(preflight.getErrorCount())
              .arg(preflight.getWarningCount()));
      if (preflightBadge) {
        const int errors = preflight.getErrorCount();
        const int warnings = preflight.getWarningCount();
        preflightBadge->setText(errors > 0
            ? QStringLiteral("PREFLIGHT  •  %1 ERRORS").arg(errors)
            : (warnings > 0
                ? QStringLiteral("PREFLIGHT  •  %1 WARNINGS").arg(warnings)
                : QStringLiteral("PREFLIGHT  •  READY")));
        QPalette badgePalette = preflightBadge->palette();
        badgePalette.setColor(QPalette::WindowText,
            errors > 0 ? QColor(220, 90, 80)
                        : (warnings > 0 ? QColor(225, 175, 70)
                                        : QColor(110, 205, 120)));
        preflightBadge->setPalette(badgePalette);
      }
    }

    int startFrame = 0;
    int endFrame = 0;
    if (service->jobFrameRangeAt(index, &startFrame, &endFrame)) {
      if (startFrameSpin) startFrameSpin->setValue(startFrame);
      if (endFrameSpin) endFrameSpin->setValue(endFrame);
    }
    const QVariantMap selective = service->jobSelectiveSettingsAt(index);
    if (excludeAdjustmentLayersCheck) {
      excludeAdjustmentLayersCheck->setChecked(
          selective.value(QStringLiteral("excludeAdjustmentLayers")).toBool());
    }
    if (excludeGuideLayersCheck) {
      excludeGuideLayersCheck->setChecked(
          selective.value(QStringLiteral("excludeGuideLayers")).toBool());
    }
    if (splitPassesCheck) {
      splitPassesCheck->setChecked(
          selective.value(QStringLiteral("splitPasses")).toBool());
    }
    if (configurePassesButton) {
      configurePassesButton->setEnabled(
          selective.value(QStringLiteral("splitPasses")).toBool());
    }
    if (resolutionPresetCombo) {
      const int preset = selective.value(QStringLiteral("resolutionPreset"), 1).toInt();
      const int comboIndex = resolutionPresetCombo->findData(preset);
      resolutionPresetCombo->setCurrentIndex(comboIndex >= 0 ? comboIndex : 1);
    }
    if (frameRangeModeCombo) {
      const int mode = selective.value(QStringLiteral("frameRangeMode"), 0).toInt();
      const int comboIndex = frameRangeModeCombo->findData(mode);
      frameRangeModeCombo->setCurrentIndex(comboIndex >= 0 ? comboIndex : 0);
      const bool selectedRangeEnabled = mode == 3;
      if (selectedRangeStartSpin) selectedRangeStartSpin->setEnabled(selectedRangeEnabled);
      if (selectedRangeEndSpin) selectedRangeEndSpin->setEnabled(selectedRangeEnabled);
      const QVariantList ranges = selective.value(
          QStringLiteral("selectedFrameRanges")).toList();
      if (addSelectedRangeButton) addSelectedRangeButton->setEnabled(selectedRangeEnabled);
      if (clearSelectedRangesButton) {
        clearSelectedRangesButton->setEnabled(selectedRangeEnabled && !ranges.isEmpty());
      }
      if (selectedRangesSummaryLabel) {
        QStringList rangeLabels;
        for (const auto& rawRange : ranges) {
          const QVariantMap range = rawRange.toMap();
          rangeLabels.append(QStringLiteral("[%1, %2)")
                                 .arg(range.value(QStringLiteral("start"), 0).toInt())
                                 .arg(range.value(QStringLiteral("end"), 1).toInt()));
        }
        selectedRangesSummaryLabel->setText(
            rangeLabels.isEmpty() ? QStringLiteral("Ranges: none")
                                  : QStringLiteral("Ranges: %1")
                                        .arg(rangeLabels.join(QStringLiteral(", "))));
      }
      if (!ranges.isEmpty()) {
        const QVariantMap firstRange = ranges.first().toMap();
        if (selectedRangeStartSpin) {
          selectedRangeStartSpin->setValue(firstRange.value(QStringLiteral("start"), 0).toInt());
        }
        if (selectedRangeEndSpin) {
          selectedRangeEndSpin->setValue(firstRange.value(QStringLiteral("end"), 1).toInt());
        }
      } else if (selectedRangeEnabled) {
        int jobStart = 0;
        int jobEnd = 1;
        if (service->jobFrameRangeAt(index, &jobStart, &jobEnd)) {
          if (selectedRangeStartSpin) selectedRangeStartSpin->setValue(jobStart);
          if (selectedRangeEndSpin) selectedRangeEndSpin->setValue(std::max(jobStart + 1, jobEnd));
        }
      }
    }
    if (regionModeCombo) {
      const int mode = selective.value(QStringLiteral("regionMode"), 0).toInt();
      const int comboIndex = regionModeCombo->findData(mode);
      regionModeCombo->setCurrentIndex(comboIndex >= 0 ? comboIndex : 0);
      const bool cropEnabled = mode != 0;
      if (cropXSpin) cropXSpin->setEnabled(cropEnabled);
      if (cropYSpin) cropYSpin->setEnabled(cropEnabled);
      if (cropWSpin) cropWSpin->setEnabled(cropEnabled);
      if (cropHSpin) cropHSpin->setEnabled(cropEnabled);
    }
    if (clearWhitelistButton) {
      clearWhitelistButton->setEnabled(
          !selective.value(QStringLiteral("layerWhitelist")).toStringList().isEmpty());
    }
    if (clearBlacklistButton) {
      clearBlacklistButton->setEnabled(
          !selective.value(QStringLiteral("layerBlacklist")).toStringList().isEmpty());
    }
    if (layerFilterSummaryLabel) {
      const QStringList whitelist = selective.value(
          QStringLiteral("layerWhitelist")).toStringList();
      const QStringList blacklist = selective.value(
          QStringLiteral("layerBlacklist")).toStringList();
      const int filterMode = selective.value(QStringLiteral("layerFilterMode"), 0).toInt();
      const QStringList modeLabels{QStringLiteral("All"), QStringLiteral("Selected"),
                                  QStringLiteral("Solo"), QStringLiteral("Visible"),
                                  QStringLiteral("Custom")};
      const QString modeText = filterMode >= 0 && filterMode < modeLabels.size()
          ? modeLabels.at(filterMode) : QStringLiteral("Unknown");
      const auto summarizeIds = [](const QStringList& ids) {
        QStringList shortened;
        for (const QString& id : ids) {
          const QString trimmed = id.trimmed();
          if (trimmed.isEmpty()) continue;
          shortened.append(trimmed.size() > 12
              ? trimmed.left(8) + QStringLiteral("…") + trimmed.right(3)
              : trimmed);
          if (shortened.size() >= 4) break;
        }
        QString result = shortened.join(QStringLiteral(", "));
        if (ids.size() > shortened.size()) {
          result += QStringLiteral(" … +%1").arg(ids.size() - shortened.size());
        }
        return result.isEmpty() ? QStringLiteral("none") : result;
      };
      layerFilterSummaryLabel->setText(
          QStringLiteral("Mode: %1\nIncluded: %2\nExcluded: %3")
              .arg(modeText, summarizeIds(whitelist), summarizeIds(blacklist)));
    }
    if (layerFilterModeCombo) {
      const int mode = selective.value(QStringLiteral("layerFilterMode"), 0).toInt();
      const int comboIndex = layerFilterModeCombo->findData(mode);
      layerFilterModeCombo->setCurrentIndex(comboIndex >= 0 ? comboIndex : 0);
    }
    if (configurePassesButton) {
      int enabledPassCount = 0;
      for (const auto& rawPass : selective.value(
               QStringLiteral("renderPasses")).toList()) {
        const QVariantMap pass = rawPass.toMap();
        if (pass.value(QStringLiteral("enabled"), true).toBool() &&
            !pass.value(QStringLiteral("name")).toString().trimmed().isEmpty()) {
          ++enabledPassCount;
        }
      }
      configurePassesButton->setText(
          enabledPassCount > 0
              ? QStringLiteral("Configure Passes (%1)…").arg(enabledPassCount)
              : QStringLiteral("Configure Passes…"));
      configurePassesButton->setEnabled(
          selective.value(QStringLiteral("splitPasses")).toBool());
    }
    if (cropXSpin) cropXSpin->setValue(selective.value(QStringLiteral("cropX"), 0).toInt());
    if (cropYSpin) cropYSpin->setValue(selective.value(QStringLiteral("cropY"), 0).toInt());
    if (cropWSpin) cropWSpin->setValue(selective.value(QStringLiteral("cropW"), 0).toInt());
    if (cropHSpin) cropHSpin->setValue(selective.value(QStringLiteral("cropH"), 0).toInt());

    float offsetX = 0.0f;
    float offsetY = 0.0f;
    float scale = 1.0f;
    float rotationDeg = 0.0f;
    if (service->jobOverlayTransformAt(index, &offsetX, &offsetY, &scale, &rotationDeg)) {
      if (overlayXSpin) overlayXSpin->setValue(offsetX);
      if (overlayYSpin) overlayYSpin->setValue(offsetY);
      if (overlayScaleSpin) overlayScaleSpin->setValue(scale);
      if (overlayRotationSpin) overlayRotationSpin->setValue(rotationDeg);
    }
    syncingJobDetails = false;
  }
 };

 RenderQueueManagerWidget::RenderQueueManagerWidget(QWidget* parent)
  : QWidget(parent), impl_(new Impl())
 {
  setAccessibleName(rqText(QStringLiteral("accessible_name"), QStringLiteral("Render Queue")));
  setAccessibleDescription(rqText(QStringLiteral("accessible_description"), QStringLiteral("Review, reorder, and monitor composition render jobs.")));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  const auto& theme = ArtifactCore::currentDCCTheme();
  const QColor managerSurface(21, 22, 26);
  const QColor queueSurface(33, 36, 41);
  const auto applySurfacePalette = [](QWidget* widget, const QColor& surface) {
    if (!widget) return;
    widget->setAutoFillBackground(true);
    widget->setBackgroundRole(QPalette::Window);
    widget->setProperty("artifactSurfaceColor", surface);
    QPalette palette = widget->palette();
    palette.setColor(QPalette::Window, surface);
    palette.setColor(QPalette::Base, surface);
    widget->setPalette(palette);
  };
  const auto markTransparentSurfaceLabel = [](QWidget* widget) {
    auto* label = qobject_cast<QLabel*>(widget);
    if (!label) return;
    label->setProperty("artifactTransparentSurfaceLabel", true);
    label->setAutoFillBackground(false);
    label->setAttribute(Qt::WA_StyledBackground, false);
  };
  setAutoFillBackground(true);
  {
    QPalette palette = this->palette();
    palette.setColor(QPalette::Window, managerSurface);
    palette.setColor(QPalette::Base, queueSurface);
    palette.setColor(QPalette::WindowText, QColor(theme.textColor));
    setPalette(palette);
  }
  
  // Header
  auto* top = new QHBoxLayout();
  top->setContentsMargins(18, 11, 52, 11);
  top->setSpacing(12);
  auto* title = new QLabel(rqText(QStringLiteral("title"), QStringLiteral("Render Manager")));
  title->setObjectName("renderQueueTitle");
  markTransparentSurfaceLabel(title);
  QFont titleFont = title->font();
  titleFont.setPointSize(titleFont.pointSize() + 3);
  titleFont.setBold(true);
  title->setFont(titleFont);
  impl_->runningCountLabel = new QLabel("0 RUNNING");
  impl_->runningCountLabel->setMinimumWidth(0);
  impl_->runningCountLabel->setAlignment(Qt::AlignCenter);
  impl_->searchEdit = new RenderQueueSearchEdit();
  impl_->searchEdit->setPlaceholderText(rqText(QStringLiteral("search"), QStringLiteral("Search jobs...")));
  impl_->searchEdit->setMinimumHeight(
      Artifact::Accessibility::scaledSize(30));
  impl_->searchEdit->setAccessibleName(QStringLiteral("Render job search"));
  impl_->searchEdit->setAccessibleDescription(
      QStringLiteral("Filter the render queue by job name or composition."));
  impl_->searchEdit->setObjectName("renderQueueSearch");
  impl_->searchEdit->setMaximumWidth(230);
  impl_->searchEdit->changed = [this](const QString& text) {
    if (!impl_) return;
    impl_->searchQuery = text;
    impl_->updateJobList();
    impl_->handleJobSelected();
  };
  impl_->addButton = new QPushButton(rqText(QStringLiteral("add_composition"), QStringLiteral("Add Composition")));
  impl_->addButton->setFixedSize(140, 32);
  impl_->addButton->setAccessibleName(QStringLiteral("Add composition"));
  impl_->addButton->setAccessibleDescription(
      QStringLiteral("Add a composition as a render job."));
  impl_->addButton->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/render_manager_add.png")));
  {
    QPalette buttonPalette = impl_->addButton->palette();
    buttonPalette.setColor(QPalette::Button, QColor(theme.selectionColor));
    buttonPalette.setColor(QPalette::ButtonText, QColor(theme.textColor));
    impl_->addButton->setAutoFillBackground(true);
    impl_->addButton->setPalette(buttonPalette);
  }
  auto* batchAllBtn = new QPushButton(QStringLiteral("Add All"));
  batchAllBtn->setAccessibleName(QStringLiteral("Add all compositions"));
  batchAllBtn->setAccessibleDescription(
      QStringLiteral("Add every composition to the render queue."));
  batchAllBtn->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/playlist_add.svg")));
  batchAllBtn->setToolTip(QStringLiteral("Add all compositions to queue"));
  auto* batchTmplBtn = new QPushButton(QStringLiteral("Batch Template"));
  batchTmplBtn->setAccessibleName(QStringLiteral("Add batch template"));
  batchTmplBtn->setAccessibleDescription(
      QStringLiteral("Add render jobs using a batch template."));
  batchTmplBtn->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/compositionmenu_presets.svg")));
  batchTmplBtn->setToolTip(QStringLiteral("Batch add using a template"));
  auto* presetButton = new QToolButton();
  presetButton->setText(QStringLiteral("Preset:  H.264 High Quality"));
  presetButton->setAccessibleName(QStringLiteral("Render preset"));
  presetButton->setAccessibleDescription(
      QStringLiteral("Choose the output preset for queued render jobs."));
  presetButton->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/compositionmenu_presets.svg")));
  presetButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  top->addWidget(title);
  top->addStretch(1);
  top->addWidget(presetButton);
  top->addWidget(impl_->addButton);
  // Search belongs with the queue heading and the compact mock exposes only
  // the primary queue-add action in this top bar.
  impl_->runningCountLabel->setVisible(false);
  batchAllBtn->setVisible(false);
  layout->addLayout(top);

  // Main Splitter
  auto* splitter = new QSplitter(Qt::Horizontal);
  splitter->setChildrenCollapsible(false);

  auto* filterSide = new QFrame();
  applySurfacePalette(filterSide, queueSurface);
  filterSide->setFrameShape(QFrame::NoFrame);
  filterSide->setAutoFillBackground(true);
  {
    QPalette palette = filterSide->palette();
    palette.setColor(QPalette::Window, queueSurface);
    palette.setColor(QPalette::Base, queueSurface);
    palette.setColor(QPalette::WindowText, QColor(theme.textColor));
    filterSide->setPalette(palette);
  }
  // The reference keeps Filters as a narrow navigation rail. At desktop
  // scaling, the old minimum consumed too much of the compact manager layout.
  filterSide->setMinimumWidth(220);
  filterSide->setMaximumWidth(244);
  auto* filterLayout = new QVBoxLayout(filterSide);
  filterLayout->setContentsMargins(12, 16, 12, 12);
  filterLayout->setSpacing(4);
  auto* filtersTitle = new QLabel(QStringLiteral("FILTERS"));
  QFont filtersTitleFont = filtersTitle->font();
  filtersTitleFont.setBold(true);
  filtersTitle->setFont(filtersTitleFont);
  filtersTitle->setVisible(false);
  const auto addFilterLabel = [&filterLayout, &theme, &applySurfacePalette,
                               &markTransparentSurfaceLabel,
                               &queueSurface](
                                  const QString& text,
                                  const QString& iconName,
                                  QLabel** countLabel = nullptr,
                                  bool active = false) -> QLabel* {
    auto* rowHost = new QWidget();
    applySurfacePalette(rowHost,
                        active ? QColor(42, 44, 49) : queueSurface);
    rowHost->setFixedHeight(36);
    auto* rowLayout = new QHBoxLayout(rowHost);
    rowLayout->setContentsMargins(10, 0, 12, 0);
    rowLayout->setSpacing(10);
    auto* icon = new QLabel();
    markTransparentSurfaceLabel(icon);
    icon->setFixedSize(20, 20);
    icon->setPixmap(loadIconWithFallback(iconName).pixmap(QSize(18, 18)));
    auto* row = new QLabel(text);
    markTransparentSurfaceLabel(row);
    row->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    auto* count = countLabel ? new QLabel(QStringLiteral("0")) : nullptr;
    if (count) {
      markTransparentSurfaceLabel(count);
      count->setMinimumWidth(26);
      count->setAlignment(Qt::AlignVCenter | Qt::AlignRight);
      *countLabel = count;
    }
    rowLayout->addWidget(icon);
    rowLayout->addWidget(row, 1);
    if (count) rowLayout->addWidget(count);
    filterLayout->addWidget(rowHost);
    return row;
  };
  impl_->filterAllLabel = addFilterLabel(
      rqText(QStringLiteral("all"), QStringLiteral("All")), QStringLiteral("Studio/render_manager_layers.png"),
      &impl_->filterAllCountLabel, true);
  impl_->filterQueuedLabel = addFilterLabel(
      rqText(QStringLiteral("ready"), QStringLiteral("Ready")), QStringLiteral("Studio/render_status_ready.svg"),
      &impl_->filterQueuedCountLabel);
  impl_->filterRunningLabel = addFilterLabel(
      rqText(QStringLiteral("rendering"), QStringLiteral("Rendering")), QStringLiteral("Studio/render_status_rendering.svg"),
      &impl_->filterRunningCountLabel);
  impl_->filterCompletedLabel = addFilterLabel(
      rqText(QStringLiteral("completed"), QStringLiteral("Completed")), QStringLiteral("Studio/render_status_completed.svg"),
      &impl_->filterCompletedCountLabel);
  impl_->filterFailedLabel = addFilterLabel(
      rqText(QStringLiteral("needs_attention"), QStringLiteral("Needs attention")), QStringLiteral("Studio/render_status_attention.svg"),
      &impl_->filterFailedCountLabel);
  auto* filterDivider = new QFrame();
  filterDivider->setFrameShape(QFrame::HLine);
  filterDivider->setFrameShadow(QFrame::Sunken);
  filterLayout->addWidget(filterDivider);
  filterLayout->addSpacing(18);
  addFilterLabel(rqText(QStringLiteral("presets"), QStringLiteral("Presets")),
                 QStringLiteral("Studio/render_manager_presets.png"), nullptr);
  addFilterLabel(rqText(QStringLiteral("history"), QStringLiteral("History")),
                 QStringLiteral("Studio/editmenu_history.svg"), nullptr);
  filterLayout->addStretch();
  splitter->addWidget(filterSide);

  impl_->jobListWidget = new RenderQueueListWidget();
  applySurfacePalette(impl_->jobListWidget, queueSurface);
  impl_->jobListWidget->setObjectName("renderQueueList");
  impl_->jobListWidget->setAccessibleName(QStringLiteral("Render jobs"));
  impl_->jobListWidget->setAccessibleDescription(
      QStringLiteral("Select, reorder, and inspect queued render jobs."));
  impl_->jobListWidget->setContextMenuPolicy(Qt::CustomContextMenu);
  impl_->jobListWidget->setDragEnabled(true);
  impl_->jobListWidget->setAcceptDrops(true);
  impl_->jobListWidget->setDropIndicatorShown(true);
  impl_->jobListWidget->setDragDropMode(QAbstractItemView::InternalMove);
  impl_->jobListWidget->setSelectionMode(QAbstractItemView::ExtendedSelection);
  impl_->jobListWidget->reordered = [this](int visibleFrom, int visibleTo) {
    if (!impl_ || !impl_->service) return;
    if (visibleFrom < 0 || visibleFrom >= impl_->visibleToSource.size()
        || visibleTo < 0 || visibleTo >= impl_->visibleToSource.size()) return;
    impl_->service->moveRenderQueue(impl_->visibleToSource[visibleFrom],
                                    impl_->visibleToSource[visibleTo]);
    impl_->syncJobsFromService();
  };
  impl_->jobListWidget->setAlternatingRowColors(false);
  impl_->jobListWidget->setSpacing(1);
  {
    QPalette palette = impl_->jobListWidget->palette();
    palette.setColor(QPalette::Base, queueSurface);
    palette.setColor(QPalette::AlternateBase, queueSurface);
    palette.setColor(QPalette::Highlight, QColor(42, 49, 58));
    palette.setColor(QPalette::HighlightedText, QColor(theme.textColor));
    impl_->jobListWidget->setPalette(palette);
  }
  impl_->jobListWidget->setMinimumWidth(500);
  
  auto* leftSide = new QWidget();
  applySurfacePalette(leftSide, queueSurface);
  leftSide->setMinimumWidth(520);
  leftSide->setAutoFillBackground(true);
  {
    QPalette palette = leftSide->palette();
    palette.setColor(QPalette::Window, queueSurface);
    palette.setColor(QPalette::Base, queueSurface);
    palette.setColor(QPalette::WindowText, QColor(theme.textColor));
    leftSide->setPalette(palette);
  }
  auto* leftLayout = new QVBoxLayout(leftSide);
  leftLayout->setContentsMargins(0, 12, 0, 0);
  leftLayout->setSpacing(8);
  auto* queueHeader = new QHBoxLayout();
  queueHeader->setContentsMargins(17, 0, 12, 0);
  auto* queueTitle = new QLabel(rqText(QStringLiteral("queue_title"), QStringLiteral("Render queue")));
  markTransparentSurfaceLabel(queueTitle);
  QFont queueTitleFont = queueTitle->font();
  queueTitleFont.setBold(true);
  queueTitle->setFont(queueTitleFont);
  impl_->queueStateLabel = new QLabel(QStringLiteral("Queue is empty"));
  QPalette queueStatePalette = impl_->queueStateLabel->palette();
  queueStatePalette.setColor(QPalette::WindowText, QColor(theme.textColor).darker(125));
  impl_->queueStateLabel->setPalette(queueStatePalette);
  queueHeader->addWidget(queueTitle);
  queueHeader->addStretch();
  top->removeWidget(impl_->searchEdit);
  queueHeader->addWidget(impl_->searchEdit);
  impl_->queueStateLabel->setVisible(false);
  leftLayout->addLayout(queueHeader);

  // Column captions make the compact rows scan like a render queue rather
  // than a stack of independent cards.  Their offsets match the preview and
  // fixed Job/Output columns in RenderQueueJobCard.
  auto* columnHeader = new QWidget();
  columnHeader->setObjectName(QStringLiteral("renderQueueColumnHeader"));
  auto* columnHeaderLayout = new QHBoxLayout(columnHeader);
  columnHeaderLayout->setContentsMargins(38, 6, 12, 0);
  columnHeaderLayout->setSpacing(14);
  const auto makeColumnCaption = [&theme, &markTransparentSurfaceLabel](
                                    const QString& text, int minimumWidth) {
    auto* caption = new QLabel(text);
    markTransparentSurfaceLabel(caption);
    caption->setMinimumWidth(minimumWidth);
    QFont font = caption->font();
    font.setPointSize(std::max(7, font.pointSize() - 1));
    font.setCapitalization(QFont::AllUppercase);
    caption->setFont(font);
    QPalette palette = caption->palette();
    palette.setColor(QPalette::WindowText, QColor(theme.textColor).darker(135));
    caption->setPalette(palette);
    return caption;
  };
  columnHeaderLayout->addWidget(makeColumnCaption(rqText(QStringLiteral("column_job"), QStringLiteral("Job")), 230));
  columnHeaderLayout->addWidget(makeColumnCaption(rqText(QStringLiteral("column_output"), QStringLiteral("Output")), 172));
  columnHeaderLayout->addWidget(makeColumnCaption(rqText(QStringLiteral("column_status"), QStringLiteral("Status")), 0), 1);
  leftLayout->addWidget(columnHeader);
  leftLayout->addWidget(impl_->jobListWidget);
  
  auto* btnLayout = new QHBoxLayout();
  btnLayout->setContentsMargins(14, 0, 0, 0);
  impl_->removeButton = new QPushButton(rqText(QStringLiteral("remove"), QStringLiteral("Remove")));
  impl_->removeButton->setAccessibleName(QStringLiteral("Remove render job"));
  impl_->removeButton->setAccessibleDescription(
      QStringLiteral("Remove the selected render job from the queue."));
  impl_->removeButton->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/delete.svg")));
  impl_->duplicateButton = new QToolButton();
  impl_->duplicateButton->setAccessibleName(QStringLiteral("Duplicate render job"));
  impl_->duplicateButton->setAccessibleDescription(
      QStringLiteral("Duplicate the selected render job."));
  impl_->duplicateButton->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/editmenu_duplicate.svg")));
  impl_->duplicateButton->setToolTip(QStringLiteral("Duplicate selected job"));
  btnLayout->addWidget(batchTmplBtn);
  btnLayout->addWidget(impl_->duplicateButton);
  impl_->applySettingsToSelectionButton =
      new QPushButton(QStringLiteral("Apply Settings"));
  impl_->applySettingsToSelectionButton->setAccessibleName(
      QStringLiteral("Apply settings to selected render jobs"));
  impl_->applySettingsToSelectionButton->setAccessibleDescription(
      QStringLiteral("Copy the current job's output settings and render backends to all selected jobs."));
  impl_->applySettingsToSelectionButton->setToolTip(
      QStringLiteral("Copy current job settings to selected jobs"));
  btnLayout->addWidget(impl_->applySettingsToSelectionButton);
  btnLayout->addStretch();
  impl_->clearButton = new RenderQueueActionButton(QStringLiteral("Clear Completed"));
  impl_->clearButton->setAccessibleName(QStringLiteral("Clear completed jobs"));
  impl_->clearButton->setAccessibleDescription(
      QStringLiteral("Remove completed jobs from the render queue."));
  impl_->clearButton->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/clear_all.svg")));
  impl_->clearButton->action = [this]() {
    if (!impl_ || !impl_->service) return;
    for (int index = impl_->service->jobCount() - 1; index >= 0; --index) {
      if (Impl::normalizeStatus(impl_->service->jobStatusAt(index)) == QStringLiteral("Completed")) {
        impl_->service->removeRenderQueueAt(index);
      }
    }
    impl_->syncJobsFromService();
  };
  btnLayout->addWidget(impl_->clearButton);
  impl_->rerunDoneFailedButton = new RenderQueueActionButton(rqText(QStringLiteral("retry_failed"), QStringLiteral("Retry Failed")));
  impl_->rerunDoneFailedButton->setAccessibleName(QStringLiteral("Retry failed jobs"));
  impl_->rerunDoneFailedButton->setAccessibleDescription(
      QStringLiteral("Reset failed jobs and start them again."));
  impl_->rerunDoneFailedButton->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/replay.svg")));
  impl_->rerunDoneFailedButton->action = [this]() {
    if (!impl_ || !impl_->service) return;
    if (impl_->service->resetCompletedAndFailedJobsForRerun() > 0) {
      impl_->service->startAllJobs();
    }
  };
  btnLayout->addWidget(impl_->rerunDoneFailedButton);
  btnLayout->addWidget(impl_->removeButton);
  btnLayout->removeWidget(impl_->removeButton);
  btnLayout->removeWidget(impl_->rerunDoneFailedButton);
  btnLayout->insertWidget(0, impl_->removeButton);
  btnLayout->insertWidget(1, impl_->rerunDoneFailedButton);
  // Keep the compact queue action strip focused on the direct job actions.
  batchTmplBtn->setVisible(false);
  impl_->duplicateButton->setVisible(false);
  impl_->applySettingsToSelectionButton->setVisible(false);
  impl_->clearButton->setVisible(false);
  leftLayout->addLayout(btnLayout);
  
  splitter->addWidget(leftSide);
  
  // Right Pane: Job Details (Scrollable)
  auto* detailScroll = new QScrollArea();
  applySurfacePalette(detailScroll, queueSurface);
  detailScroll->setMinimumWidth(337);
  detailScroll->setWidgetResizable(true);
  detailScroll->setObjectName("renderQueueDetailScroll");
  {
    QPalette palette = detailScroll->palette();
    palette.setColor(QPalette::Window, queueSurface);
    palette.setColor(QPalette::Base, queueSurface);
    detailScroll->setPalette(palette);
  }
  auto* detailWidget = new QWidget();
  applySurfacePalette(detailWidget, queueSurface);
  detailWidget->setMinimumWidth(337);
  detailWidget->setAutoFillBackground(true);
  {
    QPalette palette = detailWidget->palette();
    palette.setColor(QPalette::Window, queueSurface);
    palette.setColor(QPalette::Base, queueSurface);
    palette.setColor(QPalette::WindowText, QColor(theme.textColor));
    detailWidget->setPalette(palette);
  }
  auto* detailLayout = new QVBoxLayout(detailWidget);
  detailLayout->setContentsMargins(12, 12, 12, 12);
  detailLayout->setSpacing(8);

  auto* inspectorHeader = new QVBoxLayout();
  auto* inspectorTitle = new QLabel(rqText(QStringLiteral("job_settings"), QStringLiteral("Job settings")));
  markTransparentSurfaceLabel(inspectorTitle);
  QFont inspectorTitleFont = inspectorTitle->font();
  inspectorTitleFont.setBold(true);
  inspectorTitle->setFont(inspectorTitleFont);
  impl_->inspectorJobLabel = new QLabel(rqText(QStringLiteral("no_job"), QStringLiteral("No job selected")));
  markTransparentSurfaceLabel(impl_->inspectorJobLabel);
  QFont inspectorJobFont = impl_->inspectorJobLabel->font();
  inspectorJobFont.setBold(true);
  inspectorJobFont.setPointSize(inspectorJobFont.pointSize() + 2);
  impl_->inspectorJobLabel->setFont(inspectorJobFont);
  QPalette inspectorJobPalette = impl_->inspectorJobLabel->palette();
  inspectorJobPalette.setColor(QPalette::WindowText, QColor(theme.textColor));
  impl_->inspectorJobLabel->setPalette(inspectorJobPalette);
  inspectorHeader->addWidget(impl_->inspectorJobLabel);
  inspectorHeader->addWidget(inspectorTitle);
  detailLayout->addLayout(inspectorHeader);

  impl_->previewLabel = new QLabel(rqText(QStringLiteral("select_preview"), QStringLiteral("Select a job to preview")));
  impl_->previewLabel->setProperty("artifactSurfaceColor", queueSurface);
  impl_->previewLabel->setMinimumSize(176, 104);
  impl_->previewLabel->setMaximumSize(220, 132);
  {
    QPalette pal = impl_->previewLabel->palette();
    pal.setColor(QPalette::Window, queueSurface);
    pal.setColor(QPalette::WindowText, QColor(theme.textColor).darker(120));
    impl_->previewLabel->setAutoFillBackground(true);
    impl_->previewLabel->setPalette(pal);
  }
  impl_->previewLabel->setAlignment(Qt::AlignCenter);
  impl_->previewLabel->setScaledContents(false);
  impl_->previewSummaryLabel = new QLabel();
  markTransparentSurfaceLabel(impl_->previewSummaryLabel);
  impl_->previewSummaryLabel->setWordWrap(true);
  {
    QPalette summaryPalette = impl_->previewSummaryLabel->palette();
    summaryPalette.setColor(QPalette::WindowText, QColor(theme.textColor).darker(110));
    impl_->previewSummaryLabel->setPalette(summaryPalette);
  }
  auto* previewCard = new QFrame();
  previewCard->setFrameShape(QFrame::NoFrame);
  auto* previewCardLayout = new QHBoxLayout(previewCard);
  previewCardLayout->setContentsMargins(8, 8, 8, 8);
  previewCardLayout->setSpacing(12);
  previewCardLayout->addWidget(impl_->previewLabel);
  previewCardLayout->addWidget(impl_->previewSummaryLabel, 1,
                               Qt::AlignTop);
  detailLayout->addWidget(previewCard);

  impl_->preflightBadge = new QLabel(QStringLiteral("PREFLIGHT  •  SELECT A JOB"));
  impl_->preflightBadge->setAlignment(Qt::AlignCenter);
  impl_->preflightBadge->setMinimumHeight(26);
  detailLayout->addWidget(impl_->preflightBadge);

  // Group: Output
  auto* outputGroup = new QGroupBox(rqText(QStringLiteral("output_settings"), QStringLiteral("Output Settings")));
  applySurfacePalette(outputGroup, queueSurface);
  auto* outputLayout = new QFormLayout(outputGroup);
  impl_->outputPathEdit = new RenderQueuePathEdit();
  impl_->outputPathEdit->committed = [this](const QString& path) {
    if (!impl_ || impl_->syncingJobDetails || !impl_->service) return;
    const int index = impl_->selectedSourceIndex();
    if (index < 0 || index >= impl_->service->jobCount()) return;
    impl_->service->setJobOutputPathAt(index, path.trimmed());
    impl_->logUiEvent(QStringLiteral("Output path updated"), false);
  };
  auto* outputPathRow = new QWidget();
  auto* outputPathRowLayout = new QHBoxLayout(outputPathRow);
  outputPathRowLayout->setContentsMargins(0, 0, 0, 0);
  outputPathRowLayout->addWidget(impl_->outputPathEdit, 1);
  impl_->outputPathEdit->setAccessibleName(QStringLiteral("Render output path"));
  impl_->outputPathEdit->setAccessibleDescription(
      QStringLiteral("Enter or review the output file path for the selected render job"));
  impl_->outputBrowseButton = new RenderQueueActionButton(rqText(QStringLiteral("browse"), QStringLiteral("Browse")));
  impl_->outputBrowseButton->setAccessibleName(QStringLiteral("Browse output path"));
  impl_->outputBrowseButton->setAccessibleDescription(
      QStringLiteral("Choose the output file path for the selected render job"));
  impl_->outputBrowseButton->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/animationmenu_folder_open.svg")));
  impl_->outputBrowseButton->action = [this]() {
    if (!impl_ || !impl_->service) return;
    const int index = impl_->selectedSourceIndex();
    if (index < 0 || index >= impl_->service->jobCount()) return;
    const QString currentPath = impl_->service->jobOutputPathAt(index);
    const QString imagePatterns = ArtifactCore::FileTypeDetector::suffixPatterns(
        ArtifactCore::FileCapability::ImageExport);
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Select render output"),
        currentPath.isEmpty() ? QDir::homePath() : currentPath,
        QStringLiteral("Video and image files (*.mp4 *.mov *.avi *.mkv *.webm %1);;All files (*)").arg(imagePatterns));
    if (path.isEmpty()) return;
    impl_->outputPathEdit->setText(path);
    impl_->outputPathEdit->committed(path);
  };
  outputPathRowLayout->addWidget(impl_->outputBrowseButton);
  outputLayout->addRow("Path:", outputPathRow);
  markTransparentSurfaceLabel(outputLayout->labelForField(outputPathRow));
  impl_->outputSettingsButton = new QPushButton(rqText(QStringLiteral("format"), QStringLiteral("Format...")));
  impl_->outputSettingsButton->setAccessibleName(QStringLiteral("Render output settings"));
  impl_->outputSettingsButton->setAccessibleDescription(
      QStringLiteral("Configure format, codec, and render settings"));
  impl_->outputSettingsButton->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/compositionmenu_settings.svg")));
  outputLayout->addRow("Settings:", impl_->outputSettingsButton);
  markTransparentSurfaceLabel(
      outputLayout->labelForField(impl_->outputSettingsButton));
  impl_->outputSettingsSummaryLabel = new QLabel("Format: MP4 | Codec: H.264 | Encode: auto | Render: auto");
  markTransparentSurfaceLabel(impl_->outputSettingsSummaryLabel);
  impl_->outputSettingsSummaryLabel->setWordWrap(true);
  outputLayout->addRow("Summary:", impl_->outputSettingsSummaryLabel);
  markTransparentSurfaceLabel(
      outputLayout->labelForField(impl_->outputSettingsSummaryLabel));
  detailLayout->addWidget(outputGroup);

  // Group: Range
  auto* rangeGroup = new QGroupBox(rqText(QStringLiteral("frame_range"), QStringLiteral("Frame Range")));
  applySurfacePalette(rangeGroup, queueSurface);
  auto* rangeLayout = new QFormLayout(rangeGroup);
  impl_->startFrameSpin = new RenderQueueIntSpinBox();
  impl_->endFrameSpin = new RenderQueueIntSpinBox();
  impl_->startFrameSpin->setRange(0, 1000000);
  impl_->endFrameSpin->setRange(0, 1000000);
  impl_->startFrameSpin->setAccessibleName(QStringLiteral("Render start frame"));
  impl_->startFrameSpin->setAccessibleDescription(QStringLiteral("Set the first frame to render"));
  impl_->endFrameSpin->setAccessibleName(QStringLiteral("Render end frame"));
  impl_->endFrameSpin->setAccessibleDescription(QStringLiteral("Set the last frame to render"));
  auto commitFrameRange = [this]() {
    if (!impl_ || impl_->syncingJobDetails || !impl_->service) return;
    const int index = impl_->selectedSourceIndex();
    if (index < 0 || index >= impl_->service->jobCount()) return;
    impl_->service->setJobFrameRangeAt(index, impl_->startFrameSpin->value(),
                                       impl_->endFrameSpin->value());
  };
  impl_->startFrameSpin->committed = [commitFrameRange](int) { commitFrameRange(); };
  impl_->endFrameSpin->committed = [commitFrameRange](int) { commitFrameRange(); };
  rangeLayout->addRow("Start:", impl_->startFrameSpin);
  rangeLayout->addRow("End:", impl_->endFrameSpin);
  markTransparentSurfaceLabel(rangeLayout->labelForField(impl_->startFrameSpin));
  markTransparentSurfaceLabel(rangeLayout->labelForField(impl_->endFrameSpin));
  detailLayout->addWidget(rangeGroup);

  // Group: Selective render
  auto* selectiveGroup = new QGroupBox(rqText(QStringLiteral("selective_render"), QStringLiteral("Selective Render")));
  applySurfacePalette(selectiveGroup, queueSurface);
  auto* selectiveLayout = new QVBoxLayout(selectiveGroup);
  impl_->excludeAdjustmentLayersCheck = new QCheckBox(
      QStringLiteral("Exclude Adjustment Layers"));
  impl_->excludeAdjustmentLayersCheck->setAccessibleName(
      QStringLiteral("Exclude adjustment layers"));
  impl_->excludeAdjustmentLayersCheck->setAccessibleDescription(
      QStringLiteral("Skip adjustment layers when rendering this job."));
  impl_->excludeGuideLayersCheck = new QCheckBox(
      QStringLiteral("Exclude Guide Layers"));
  impl_->excludeGuideLayersCheck->setAccessibleName(
      QStringLiteral("Exclude guide layers"));
  impl_->excludeGuideLayersCheck->setAccessibleDescription(
      QStringLiteral("Skip guide layers when rendering this job."));
  impl_->splitPassesCheck = new QCheckBox(QStringLiteral("Split Passes"));
  impl_->splitPassesCheck->setAccessibleName(QStringLiteral("Split render passes"));
  impl_->splitPassesCheck->setAccessibleDescription(
      QStringLiteral("Render enabled named passes as separate outputs."));
  selectiveLayout->addWidget(impl_->excludeAdjustmentLayersCheck);
  selectiveLayout->addWidget(impl_->excludeGuideLayersCheck);
  selectiveLayout->addWidget(impl_->splitPassesCheck);
  impl_->configurePassesButton = new QPushButton(QStringLiteral("Configure Passes…"));
  impl_->configurePassesButton->setAccessibleName(QStringLiteral("Configure render passes"));
  impl_->configurePassesButton->setAccessibleDescription(
      QStringLiteral("Edit the names of the enabled split render passes."));
  impl_->configurePassesButton->setEnabled(false);
  selectiveLayout->addWidget(impl_->configurePassesButton);
  auto* resolutionRow = new QHBoxLayout();
  resolutionRow->addWidget(new QLabel(QStringLiteral("Resolution:")));
  impl_->resolutionPresetCombo = new QComboBox();
  impl_->resolutionPresetCombo->addItem(QStringLiteral("Custom"), 0);
  impl_->resolutionPresetCombo->addItem(QStringLiteral("Composition"), 1);
  impl_->resolutionPresetCombo->addItem(QStringLiteral("Half"), 2);
  impl_->resolutionPresetCombo->addItem(QStringLiteral("Third"), 3);
  impl_->resolutionPresetCombo->addItem(QStringLiteral("Quarter"), 4);
  impl_->resolutionPresetCombo->setAccessibleName(QStringLiteral("Render resolution preset"));
  impl_->resolutionPresetCombo->setAccessibleDescription(
      QStringLiteral("Choose the output resolution preset for this render job."));
  resolutionRow->addWidget(impl_->resolutionPresetCombo, 1);
  selectiveLayout->addLayout(resolutionRow);
  auto* rangeModeRow = new QHBoxLayout();
  rangeModeRow->addWidget(new QLabel(QStringLiteral("Frame Range:")));
  impl_->frameRangeModeCombo = new QComboBox();
  impl_->frameRangeModeCombo->addItem(QStringLiteral("Composition"), 0);
  impl_->frameRangeModeCombo->addItem(QStringLiteral("Work Area"), 1);
  impl_->frameRangeModeCombo->addItem(QStringLiteral("Custom"), 2);
  impl_->frameRangeModeCombo->addItem(QStringLiteral("Selected Frames"), 3);
  impl_->frameRangeModeCombo->addItem(QStringLiteral("Current Frame"), 4);
  impl_->frameRangeModeCombo->setAccessibleName(QStringLiteral("Render frame range mode"));
  impl_->frameRangeModeCombo->setAccessibleDescription(
      QStringLiteral("Choose composition, work area, custom, selected, or current frame output."));
  rangeModeRow->addWidget(impl_->frameRangeModeCombo, 1);
  selectiveLayout->addLayout(rangeModeRow);
  auto* selectedRangeRow = new QHBoxLayout();
  selectedRangeRow->addWidget(new QLabel(QStringLiteral("Selected range:")));
  impl_->selectedRangeStartSpin = new RenderQueueIntSpinBox();
  impl_->selectedRangeEndSpin = new RenderQueueIntSpinBox();
  for (auto* spin : {impl_->selectedRangeStartSpin,
                     impl_->selectedRangeEndSpin}) {
    spin->setRange(std::numeric_limits<int>::min(),
                   std::numeric_limits<int>::max());
    spin->setEnabled(false);
  }
  impl_->selectedRangeStartSpin->setAccessibleName(
      QStringLiteral("Selected frame range start"));
  impl_->selectedRangeEndSpin->setAccessibleName(
      QStringLiteral("Selected frame range end"));
  selectedRangeRow->addWidget(impl_->selectedRangeStartSpin);
  selectedRangeRow->addWidget(new QLabel(QStringLiteral("to")));
  selectedRangeRow->addWidget(impl_->selectedRangeEndSpin);
  impl_->addSelectedRangeButton = new QPushButton(QStringLiteral("Add Range"));
  impl_->clearSelectedRangesButton = new QPushButton(QStringLiteral("Clear Ranges"));
  impl_->addSelectedRangeButton->setEnabled(false);
  impl_->clearSelectedRangesButton->setEnabled(false);
  selectedRangeRow->addWidget(impl_->addSelectedRangeButton);
  selectedRangeRow->addWidget(impl_->clearSelectedRangesButton);
  selectiveLayout->addLayout(selectedRangeRow);
  impl_->selectedRangesSummaryLabel = new QLabel(QStringLiteral("Ranges: none"));
  impl_->selectedRangesSummaryLabel->setWordWrap(true);
  impl_->selectedRangesSummaryLabel->setAccessibleName(
      QStringLiteral("Selected frame ranges summary"));
  selectiveLayout->addWidget(impl_->selectedRangesSummaryLabel);
  auto* regionModeRow = new QHBoxLayout();
  regionModeRow->addWidget(new QLabel(QStringLiteral("Region:")));
  impl_->regionModeCombo = new QComboBox();
  impl_->regionModeCombo->addItem(QStringLiteral("Full"), 0);
  impl_->regionModeCombo->addItem(QStringLiteral("Region of Interest"), 1);
  impl_->regionModeCombo->addItem(QStringLiteral("Custom Crop"), 2);
  impl_->regionModeCombo->setAccessibleName(QStringLiteral("Render region mode"));
  regionModeRow->addWidget(impl_->regionModeCombo, 1);
  selectiveLayout->addLayout(regionModeRow);
  auto* layerFilterRow = new QHBoxLayout();
  layerFilterRow->addWidget(new QLabel(QStringLiteral("Layers:")));
  impl_->layerFilterModeCombo = new QComboBox();
  impl_->layerFilterModeCombo->addItem(QStringLiteral("All Layers"), 0);
  impl_->layerFilterModeCombo->addItem(QStringLiteral("Selected Layers"), 1);
  impl_->layerFilterModeCombo->addItem(QStringLiteral("Solo Layers"), 2);
  impl_->layerFilterModeCombo->addItem(QStringLiteral("Visible Layers"), 3);
  impl_->layerFilterModeCombo->addItem(QStringLiteral("Custom Layers"), 4);
  impl_->layerFilterModeCombo->setAccessibleName(QStringLiteral("Render layer filter mode"));
  impl_->layerFilterModeCombo->setAccessibleDescription(
      QStringLiteral("Choose which layers are included in this render job."));
  layerFilterRow->addWidget(impl_->layerFilterModeCombo, 1);
  selectiveLayout->addLayout(layerFilterRow);
  impl_->useSelectedLayersButton = new QPushButton(
      QStringLiteral("Use Current Selection"));
  impl_->useSelectedLayersButton->setAccessibleName(
      QStringLiteral("Use current layer selection for render"));
  impl_->useSelectedLayersButton->setAccessibleDescription(
      QStringLiteral("Copy the current layer selection into the Custom Layers filter."));
  selectiveLayout->addWidget(impl_->useSelectedLayersButton);
  impl_->excludeSelectedLayersButton = new QPushButton(
      QStringLiteral("Exclude Current Selection"));
  impl_->excludeSelectedLayersButton->setAccessibleName(
      QStringLiteral("Exclude current layer selection from render"));
  impl_->excludeSelectedLayersButton->setAccessibleDescription(
      QStringLiteral("Add the current layer selection to the render blacklist."));
  selectiveLayout->addWidget(impl_->excludeSelectedLayersButton);
  auto* layerFilterClearRow = new QHBoxLayout();
  impl_->clearWhitelistButton = new QPushButton(QStringLiteral("Clear Included"));
  impl_->clearBlacklistButton = new QPushButton(QStringLiteral("Clear Excluded"));
  impl_->clearWhitelistButton->setAccessibleName(QStringLiteral("Clear included layers"));
  impl_->clearBlacklistButton->setAccessibleName(QStringLiteral("Clear excluded layers"));
  layerFilterClearRow->addWidget(impl_->clearWhitelistButton);
  layerFilterClearRow->addWidget(impl_->clearBlacklistButton);
  selectiveLayout->addLayout(layerFilterClearRow);
  impl_->layerFilterSummaryLabel = new QLabel(QStringLiteral(
      "Mode: All\nIncluded: none\nExcluded: none"));
  impl_->layerFilterSummaryLabel->setWordWrap(true);
  impl_->layerFilterSummaryLabel->setAccessibleName(
      QStringLiteral("Render layer filter summary"));
  selectiveLayout->addWidget(impl_->layerFilterSummaryLabel);
  auto* cropGrid = new QGridLayout();
  cropGrid->addWidget(new QLabel(QStringLiteral("Crop X:")), 0, 0);
  cropGrid->addWidget(new QLabel(QStringLiteral("Crop Y:")), 0, 2);
  cropGrid->addWidget(new QLabel(QStringLiteral("Width:")), 1, 0);
  cropGrid->addWidget(new QLabel(QStringLiteral("Height:")), 1, 2);
  impl_->cropXSpin = new RenderQueueIntSpinBox();
  impl_->cropYSpin = new RenderQueueIntSpinBox();
  impl_->cropWSpin = new RenderQueueIntSpinBox();
  impl_->cropHSpin = new RenderQueueIntSpinBox();
  for (auto* spin : {impl_->cropXSpin, impl_->cropYSpin,
                     impl_->cropWSpin, impl_->cropHSpin}) {
    spin->setRange(0, 1000000);
  }
  impl_->cropXSpin->setAccessibleName(QStringLiteral("Crop X"));
  impl_->cropYSpin->setAccessibleName(QStringLiteral("Crop Y"));
  impl_->cropWSpin->setAccessibleName(QStringLiteral("Crop width"));
  impl_->cropHSpin->setAccessibleName(QStringLiteral("Crop height"));
  cropGrid->addWidget(impl_->cropXSpin, 0, 1);
  cropGrid->addWidget(impl_->cropYSpin, 0, 3);
  cropGrid->addWidget(impl_->cropWSpin, 1, 1);
  cropGrid->addWidget(impl_->cropHSpin, 1, 3);
  selectiveLayout->addLayout(cropGrid);
  detailLayout->addWidget(selectiveGroup);

  auto commitSelectiveSetting = [this](const QString& key, bool value) {
    if (!impl_ || impl_->syncingJobDetails || !impl_->service) {
      return;
    }
    const int index = impl_->selectedSourceIndex();
    if (index < 0 || index >= impl_->service->jobCount()) {
      return;
    }
    QVariantMap settings = impl_->service->jobSelectiveSettingsAt(index);
    settings.insert(key, value);
    impl_->service->setJobSelectiveSettingsAt(index, settings);
    impl_->syncDetailEditorsFromJob(index);
  };
  connect(impl_->excludeAdjustmentLayersCheck, &QCheckBox::toggled, this,
          [commitSelectiveSetting](bool checked) {
            commitSelectiveSetting(QStringLiteral("excludeAdjustmentLayers"), checked);
          });
  connect(impl_->excludeGuideLayersCheck, &QCheckBox::toggled, this,
          [commitSelectiveSetting](bool checked) {
            commitSelectiveSetting(QStringLiteral("excludeGuideLayers"), checked);
          });
  connect(impl_->splitPassesCheck, &QCheckBox::toggled, this,
          [this, commitSelectiveSetting](bool checked) {
            if (!checked || !impl_ || impl_->syncingJobDetails ||
                !impl_->service) {
              commitSelectiveSetting(QStringLiteral("splitPasses"), checked);
              return;
            }
            const int index = impl_->selectedSourceIndex();
            if (index < 0 || index >= impl_->service->jobCount()) {
              return;
            }
            QVariantMap settings = impl_->service->jobSelectiveSettingsAt(index);
            settings.insert(QStringLiteral("splitPasses"), true);
            const QVariantList existingPasses = settings.value(
                QStringLiteral("renderPasses")).toList();
            if (existingPasses.isEmpty()) {
              QVariantMap beautyPass;
              beautyPass.insert(QStringLiteral("name"), QStringLiteral("Beauty"));
              beautyPass.insert(QStringLiteral("layerFilter"), 0);
              beautyPass.insert(QStringLiteral("enabled"), true);
              QVariantList defaultPasses;
              defaultPasses.append(beautyPass);
              settings.insert(QStringLiteral("renderPasses"), defaultPasses);
            }
            impl_->service->setJobSelectiveSettingsAt(index, settings);
            impl_->syncDetailEditorsFromJob(index);
          });
  connect(impl_->configurePassesButton, &QPushButton::clicked, this, [this]() {
    if (!impl_ || !impl_->service || !impl_->configurePassesButton) {
      return;
    }
    const int index = impl_->selectedSourceIndex();
    if (index < 0 || index >= impl_->service->jobCount()) {
      return;
    }
    const QVariantMap current = impl_->service->jobSelectiveSettingsAt(index);
    QStringList currentNames;
    for (const auto& rawPass : current.value(QStringLiteral("renderPasses")).toList()) {
      const QVariantMap pass = rawPass.toMap();
      if (pass.value(QStringLiteral("enabled"), true).toBool()) {
        const QString name = pass.value(QStringLiteral("name")).toString().trimmed();
        if (!name.isEmpty()) {
          currentNames.append(name);
        }
      }
    }
    bool accepted = false;
    const QString text = QInputDialog::getText(
        this, QStringLiteral("Configure Render Passes"),
        QStringLiteral("Enabled pass names (comma separated):"),
        QLineEdit::Normal, currentNames.join(QStringLiteral(", ")), &accepted);
    if (!accepted) {
      return;
    }
    QStringList names;
    for (const QString& rawName : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
      const QString name = rawName.trimmed();
      if (!name.isEmpty() && !names.contains(name, Qt::CaseInsensitive)) {
        names.append(name);
      }
    }
    if (names.isEmpty()) {
      return;
    }
    QVariantList passes;
    for (const QString& name : names) {
      QVariantMap pass;
      // The dialog only edits names. Keep per-pass layer filters and AOV /
      // Deep overrides for passes whose name is unchanged, otherwise a rename
      // would silently drop settings authored through JSON import or API.
      for (const auto& rawPass : current.value(QStringLiteral("renderPasses")).toList()) {
        const QVariantMap existing = rawPass.toMap();
        if (existing.value(QStringLiteral("name")).toString().trimmed()
                .compare(name, Qt::CaseInsensitive) == 0) {
          pass = existing;
          break;
        }
      }
      pass.insert(QStringLiteral("name"), name);
      if (!pass.contains(QStringLiteral("layerFilter"))) {
        pass.insert(QStringLiteral("layerFilter"), 0);
      }
      if (!pass.contains(QStringLiteral("enabled"))) {
        pass.insert(QStringLiteral("enabled"), true);
      }
      passes.append(pass);
    }
    QVariantMap settings = current;
    settings.insert(QStringLiteral("splitPasses"), true);
    settings.insert(QStringLiteral("renderPasses"), passes);
    impl_->service->setJobSelectiveSettingsAt(index, settings);
    impl_->syncDetailEditorsFromJob(index);
  });
  connect(impl_->resolutionPresetCombo,
          QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          [this](int comboIndex) {
            if (!impl_ || impl_->syncingJobDetails || !impl_->service ||
                !impl_->resolutionPresetCombo) {
              return;
            }
            const int index = impl_->selectedSourceIndex();
            if (index < 0 || index >= impl_->service->jobCount()) {
              return;
            }
            QVariantMap settings = impl_->service->jobSelectiveSettingsAt(index);
            settings.insert(QStringLiteral("resolutionPreset"),
                            impl_->resolutionPresetCombo->itemData(comboIndex));
            impl_->service->setJobSelectiveSettingsAt(index, settings);
            impl_->syncDetailEditorsFromJob(index);
          });
  auto commitSelectiveCombo = [this](QComboBox* combo, const QString& key) {
    if (!impl_ || impl_->syncingJobDetails || !impl_->service || !combo) {
      return;
    }
    const int index = impl_->selectedSourceIndex();
    if (index < 0 || index >= impl_->service->jobCount()) {
      return;
    }
    QVariantMap settings = impl_->service->jobSelectiveSettingsAt(index);
    settings.insert(key, combo->currentData());
    if (key == QStringLiteral("frameRangeMode") &&
        combo->currentData().toInt() == 3 &&
        settings.value(QStringLiteral("selectedFrameRanges")).toList().isEmpty()) {
      int startFrame = 0;
      int endFrame = 0;
      if (impl_->service->jobFrameRangeAt(index, &startFrame, &endFrame) &&
          endFrame > startFrame) {
        QVariantMap initialRange;
        initialRange.insert(QStringLiteral("start"), startFrame);
        initialRange.insert(QStringLiteral("end"), endFrame);
        settings.insert(QStringLiteral("selectedFrameRanges"),
                        QVariantList{initialRange});
      }
    }
    impl_->service->setJobSelectiveSettingsAt(index, settings);
    impl_->syncDetailEditorsFromJob(index);
  };
  auto commitSelectedRange = [this]() {
    if (!impl_ || impl_->syncingJobDetails || !impl_->service ||
        !impl_->selectedRangeStartSpin || !impl_->selectedRangeEndSpin) {
      return;
    }
    const int index = impl_->selectedSourceIndex();
    if (index < 0 || index >= impl_->service->jobCount()) {
      return;
    }
    const int start = impl_->selectedRangeStartSpin->value();
    const int end = impl_->selectedRangeEndSpin->value();
    if (end <= start) {
      impl_->selectedRangeEndSpin->setValue(start + 1);
    }
    QVariantMap settings = impl_->service->jobSelectiveSettingsAt(index);
    QVariantMap range;
    range.insert(QStringLiteral("start"), start);
    range.insert(QStringLiteral("end"),
                 std::max(end, start + 1));
    settings.insert(QStringLiteral("selectedFrameRanges"),
                    QVariantList{range});
    settings.insert(QStringLiteral("frameRangeMode"), 3);
    impl_->service->setJobSelectiveSettingsAt(index, settings);
    impl_->syncDetailEditorsFromJob(index);
  };
  connect(impl_->frameRangeModeCombo,
          QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          [this, commitSelectiveCombo](int) {
            commitSelectiveCombo(impl_->frameRangeModeCombo,
                                 QStringLiteral("frameRangeMode"));
          });
  impl_->selectedRangeStartSpin->committed =
      [commitSelectedRange](int) { commitSelectedRange(); };
  impl_->selectedRangeEndSpin->committed =
      [commitSelectedRange](int) { commitSelectedRange(); };
  connect(impl_->addSelectedRangeButton, &QPushButton::clicked, this,
          [this]() {
            if (!impl_ || impl_->syncingJobDetails || !impl_->service ||
                !impl_->selectedRangeStartSpin || !impl_->selectedRangeEndSpin) {
              return;
            }
            const int index = impl_->selectedSourceIndex();
            if (index < 0 || index >= impl_->service->jobCount()) return;
            const int start = impl_->selectedRangeStartSpin->value();
            const int end = impl_->selectedRangeEndSpin->value();
            if (end <= start) return;
            QVariantMap settings = impl_->service->jobSelectiveSettingsAt(index);
            QVariantList ranges = settings.value(
                QStringLiteral("selectedFrameRanges")).toList();
            for (const auto &rawRange : ranges) {
              const QVariantMap existing = rawRange.toMap();
              if (existing.value(QStringLiteral("start")).toInt() == start &&
                  existing.value(QStringLiteral("end")).toInt() == end) {
                impl_->syncDetailEditorsFromJob(index);
                return;
              }
            }
            QVariantMap range;
            range.insert(QStringLiteral("start"), start);
            range.insert(QStringLiteral("end"), end);
            ranges.append(range);
            std::sort(ranges.begin(), ranges.end(), [](const QVariant &left,
                                                       const QVariant &right) {
              const QVariantMap lhs = left.toMap();
              const QVariantMap rhs = right.toMap();
              const int lhsStart = lhs.value(QStringLiteral("start")).toInt();
              const int rhsStart = rhs.value(QStringLiteral("start")).toInt();
              if (lhsStart != rhsStart) return lhsStart < rhsStart;
              return lhs.value(QStringLiteral("end")).toInt() <
                     rhs.value(QStringLiteral("end")).toInt();
            });
            QVariantList mergedRanges;
            for (const auto &rawRange : ranges) {
              const QVariantMap current = rawRange.toMap();
              const int currentStart = current.value(QStringLiteral("start")).toInt();
              const int currentEnd = current.value(QStringLiteral("end")).toInt();
              if (!mergedRanges.isEmpty()) {
                QVariantMap previous = mergedRanges.last().toMap();
                const int previousEnd = previous.value(QStringLiteral("end")).toInt();
                if (currentStart <= previousEnd) {
                  previous.insert(QStringLiteral("end"),
                                  std::max(previousEnd, currentEnd));
                  mergedRanges.last() = previous;
                  continue;
                }
              }
              mergedRanges.append(current);
            }
            settings.insert(QStringLiteral("selectedFrameRanges"), mergedRanges);
            settings.insert(QStringLiteral("frameRangeMode"), 3);
            impl_->service->setJobSelectiveSettingsAt(index, settings);
            impl_->syncDetailEditorsFromJob(index);
          });
  connect(impl_->clearSelectedRangesButton, &QPushButton::clicked, this,
          [this]() {
            if (!impl_ || impl_->syncingJobDetails || !impl_->service) return;
            const int index = impl_->selectedSourceIndex();
            if (index < 0 || index >= impl_->service->jobCount()) return;
            QVariantMap settings = impl_->service->jobSelectiveSettingsAt(index);
            settings.insert(QStringLiteral("selectedFrameRanges"), QVariantList{});
            impl_->service->setJobSelectiveSettingsAt(index, settings);
            impl_->syncDetailEditorsFromJob(index);
          });
  connect(impl_->regionModeCombo,
          QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          [this, commitSelectiveCombo](int) {
            commitSelectiveCombo(impl_->regionModeCombo,
                                 QStringLiteral("regionMode"));
            if (impl_ && impl_->regionModeCombo) {
              const bool cropEnabled = impl_->regionModeCombo->currentData().toInt() != 0;
              if (impl_->cropXSpin) impl_->cropXSpin->setEnabled(cropEnabled);
              if (impl_->cropYSpin) impl_->cropYSpin->setEnabled(cropEnabled);
              if (impl_->cropWSpin) impl_->cropWSpin->setEnabled(cropEnabled);
              if (impl_->cropHSpin) impl_->cropHSpin->setEnabled(cropEnabled);
            }
          });
  connect(impl_->layerFilterModeCombo,
          QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          [this](int comboIndex) {
            if (!impl_ || impl_->syncingJobDetails || !impl_->service ||
                !impl_->layerFilterModeCombo) {
              return;
            }
            const int index = impl_->selectedSourceIndex();
            if (index < 0 || index >= impl_->service->jobCount()) {
              return;
            }
            QVariantMap settings = impl_->service->jobSelectiveSettingsAt(index);
            settings.insert(QStringLiteral("layerFilterMode"),
                            impl_->layerFilterModeCombo->itemData(comboIndex));
            impl_->service->setJobSelectiveSettingsAt(index, settings);
            impl_->syncDetailEditorsFromJob(index);
          });
  connect(impl_->useSelectedLayersButton, &QPushButton::clicked, this, [this]() {
    if (!impl_ || !impl_->service) {
      return;
    }
    const QStringList whitelist =
        RenderQueueManagerSupport::selectedLayerIdsInOrder();
    if (whitelist.isEmpty()) {
      return;
    }
    const int index = impl_->selectedSourceIndex();
    if (index < 0 || index >= impl_->service->jobCount()) {
      return;
    }
    QVariantMap settings = impl_->service->jobSelectiveSettingsAt(index);
    settings.insert(QStringLiteral("layerFilterMode"), 4);
    settings.insert(QStringLiteral("layerWhitelist"), whitelist);
    QStringList blacklist = settings.value(QStringLiteral("layerBlacklist"))
                                .toStringList();
    for (const QString& id : whitelist) {
      blacklist.removeAll(id);
    }
    settings.insert(QStringLiteral("layerBlacklist"), blacklist);
    impl_->service->setJobSelectiveSettingsAt(index, settings);
    impl_->syncDetailEditorsFromJob(index);
  });
  connect(impl_->excludeSelectedLayersButton, &QPushButton::clicked, this, [this]() {
    if (!impl_ || !impl_->service) {
      return;
    }
    const QStringList selectedLayerIds =
        RenderQueueManagerSupport::selectedLayerIdsInOrder();
    if (selectedLayerIds.isEmpty()) {
      return;
    }
    const int index = impl_->selectedSourceIndex();
    if (index < 0 || index >= impl_->service->jobCount()) {
      return;
    }
    QVariantMap settings = impl_->service->jobSelectiveSettingsAt(index);
    QStringList blacklist = settings.value(QStringLiteral("layerBlacklist"))
                                .toStringList();
    for (const QString& id : selectedLayerIds) {
      if (!blacklist.contains(id)) {
        blacklist.append(id);
      }
    }
    if (blacklist.isEmpty()) {
      return;
    }
    QStringList whitelist = settings.value(QStringLiteral("layerWhitelist"))
                                .toStringList();
    for (const QString& id : blacklist) {
      whitelist.removeAll(id);
    }
    settings.insert(QStringLiteral("layerWhitelist"), whitelist);
    settings.insert(QStringLiteral("layerBlacklist"), blacklist);
    impl_->service->setJobSelectiveSettingsAt(index, settings);
    impl_->syncDetailEditorsFromJob(index);
  });
  auto clearLayerFilterList = [this](const QString& key) {
    if (!impl_ || !impl_->service) {
      return;
    }
    const int index = impl_->selectedSourceIndex();
    if (index < 0 || index >= impl_->service->jobCount()) {
      return;
    }
    QVariantMap settings = impl_->service->jobSelectiveSettingsAt(index);
    settings.insert(key, QStringList{});
    impl_->service->setJobSelectiveSettingsAt(index, settings);
    impl_->syncDetailEditorsFromJob(index);
  };
  connect(impl_->clearWhitelistButton, &QPushButton::clicked, this,
          [clearLayerFilterList]() {
            clearLayerFilterList(QStringLiteral("layerWhitelist"));
          });
  connect(impl_->clearBlacklistButton, &QPushButton::clicked, this,
          [clearLayerFilterList]() {
            clearLayerFilterList(QStringLiteral("layerBlacklist"));
          });
  auto commitCrop = [this]() {
    if (!impl_ || impl_->syncingJobDetails || !impl_->service) {
      return;
    }
    const int index = impl_->selectedSourceIndex();
    if (index < 0 || index >= impl_->service->jobCount()) {
      return;
    }
    QVariantMap settings = impl_->service->jobSelectiveSettingsAt(index);
    settings.insert(QStringLiteral("cropX"), impl_->cropXSpin->value());
    settings.insert(QStringLiteral("cropY"), impl_->cropYSpin->value());
    settings.insert(QStringLiteral("cropW"), impl_->cropWSpin->value());
    settings.insert(QStringLiteral("cropH"), impl_->cropHSpin->value());
    impl_->service->setJobSelectiveSettingsAt(index, settings);
    impl_->syncDetailEditorsFromJob(index);
  };
  impl_->cropXSpin->committed = [commitCrop](int) { commitCrop(); };
  impl_->cropYSpin->committed = [commitCrop](int) { commitCrop(); };
  impl_->cropWSpin->committed = [commitCrop](int) { commitCrop(); };
  impl_->cropHSpin->committed = [commitCrop](int) { commitCrop(); };

  // Group: Overlay
  auto* overlayGroup = new QGroupBox("Overlay Transform");
  auto* overlayLayout = new QFormLayout(overlayGroup);
  impl_->overlayXSpin = new RenderQueueDoubleSpinBox();
  impl_->overlayYSpin = new RenderQueueDoubleSpinBox();
  impl_->overlayScaleSpin = new RenderQueueDoubleSpinBox();
  impl_->overlayScaleSpin->setValue(1.0);
  impl_->overlayRotationSpin = new RenderQueueDoubleSpinBox();
  auto commitOverlay = [this]() {
    if (!impl_ || impl_->syncingJobDetails || !impl_->service) return;
    const int index = impl_->selectedSourceIndex();
    if (index < 0 || index >= impl_->service->jobCount()) return;
    impl_->service->setJobOverlayTransform(index,
        static_cast<float>(impl_->overlayXSpin->value()),
        static_cast<float>(impl_->overlayYSpin->value()),
        static_cast<float>(impl_->overlayScaleSpin->value()),
        static_cast<float>(impl_->overlayRotationSpin->value()));
  };
  impl_->overlayXSpin->committed = [commitOverlay](double) { commitOverlay(); };
  impl_->overlayYSpin->committed = [commitOverlay](double) { commitOverlay(); };
  impl_->overlayScaleSpin->committed = [commitOverlay](double) { commitOverlay(); };
  impl_->overlayRotationSpin->committed = [commitOverlay](double) { commitOverlay(); };
  overlayLayout->addRow("X Offset:", impl_->overlayXSpin);
  overlayLayout->addRow("Y Offset:", impl_->overlayYSpin);
  overlayLayout->addRow("Scale:", impl_->overlayScaleSpin);
  overlayLayout->addRow("Rotation:", impl_->overlayRotationSpin);
  detailLayout->addWidget(overlayGroup);

  detailLayout->addStretch();
  detailScroll->setWidget(detailWidget);
  splitter->addWidget(detailScroll);
  splitter->setStretchFactor(0, 0);
  splitter->setStretchFactor(1, 3);
  splitter->setStretchFactor(2, 2);
  // Reference balance: narrow navigation, broad queue, focused inspector.
  // Values are logical pixels and leave room for DPI scaling.
  splitter->setSizes({218, 697, 337});
  layout->addWidget(splitter, 1);

  auto* historyGroup = new QGroupBox("Activity log");
  applySurfacePalette(historyGroup, queueSurface);
  historyGroup->setAutoFillBackground(true);
  {
    QPalette palette = historyGroup->palette();
    palette.setColor(QPalette::Window, managerSurface);
    palette.setColor(QPalette::Base, managerSurface);
    palette.setColor(QPalette::WindowText, QColor(theme.textColor));
    historyGroup->setPalette(palette);
  }
  auto* historyLayout = new QVBoxLayout(historyGroup);
  impl_->historyListWidget = new QListWidget();
  impl_->historyListWidget->setObjectName("renderQueueHistory");
  {
    QPalette palette = impl_->historyListWidget->palette();
    palette.setColor(QPalette::Base, managerSurface);
    palette.setColor(QPalette::AlternateBase, managerSurface);
    impl_->historyListWidget->setPalette(palette);
  }
  impl_->historyListWidget->setAccessibleName(QStringLiteral("Render history"));
  impl_->historyListWidget->setAccessibleDescription(
      QStringLiteral("Review completed and failed render job history."));
  impl_->historyListWidget->setContextMenuPolicy(Qt::CustomContextMenu);
  historyLayout->addWidget(impl_->historyListWidget, 1);
  connect(impl_->historyListWidget, &QListWidget::customContextMenuRequested,
          this, [this](const QPoint& position) {
            if (!impl_ || !impl_->historyListWidget || !impl_->service) return;
            auto* item = impl_->historyListWidget->itemAt(position);
            if (!item) return;
            const int index = item->data(Qt::UserRole).toInt();
            if (index < 0 || index >= impl_->service->jobCount()) return;
            QMenu menu(this);
            QAction* retry = menu.addAction(QStringLiteral("Retry Job"));
            QAction* reveal = menu.addAction(QStringLiteral("Reveal Output"));
            const QAction* chosen = menu.exec(
                impl_->historyListWidget->viewport()->mapToGlobal(position));
            if (chosen == retry) {
              impl_->service->resetJobForRerun(index);
              impl_->service->startRenderQueueAt(index);
              impl_->postHistoryMessage(QStringLiteral("Retry requested from history"), index);
            } else if (chosen == reveal) {
              const QString path = impl_->service->jobOutputPathAt(index);
              if (!path.trimmed().isEmpty()) {
                QDesktopServices::openUrl(
                    QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
              }
            }
          });
  auto* historyButtonLayout = new QHBoxLayout();
  impl_->clearHistoryButton = new QPushButton("Clear");
  impl_->exportHistoryButton = new QPushButton("Export...");
  impl_->clearHistoryButton->setAccessibleName(QStringLiteral("Clear render history"));
  impl_->clearHistoryButton->setAccessibleDescription(
      QStringLiteral("Remove all entries from the render history."));
  impl_->exportHistoryButton->setAccessibleName(QStringLiteral("Export render history"));
  impl_->exportHistoryButton->setAccessibleDescription(
      QStringLiteral("Save the render history to a file."));
  impl_->clearHistoryButton->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/clear_all.svg")));
  impl_->exportHistoryButton->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/figma_render_export.svg")));
  historyButtonLayout->addWidget(impl_->clearHistoryButton);
  historyButtonLayout->addWidget(impl_->exportHistoryButton);
  historyButtonLayout->addStretch();
  historyLayout->addLayout(historyButtonLayout);
  // The queue is the primary surface; history starts collapsed as a single
  // activity strip and remains available from the History filter.
  impl_->historyListWidget->setVisible(false);
  impl_->clearHistoryButton->setVisible(false);
  impl_->exportHistoryButton->setVisible(false);
  historyGroup->setFixedHeight(52);
  leftLayout->addWidget(historyGroup);
  impl_->loadHistory();

  // Bottom
  impl_->totalProgressBar = new QProgressBar();
  impl_->summaryLabel = new QLabel("Ready");
  markTransparentSurfaceLabel(impl_->summaryLabel);
  impl_->statusLabel = new QLabel("No active jobs");
  markTransparentSurfaceLabel(impl_->statusLabel);
  impl_->startButton = new QPushButton("Render ready jobs");
  auto* renderPrimaryStyle = new RenderQueuePrimaryButtonStyle();
  renderPrimaryStyle->setParent(impl_->startButton);
  impl_->startButton->setStyle(renderPrimaryStyle);
  impl_->startButton->setAccessibleName(QStringLiteral("Start render queue"));
  impl_->startButton->setAccessibleDescription(
      QStringLiteral("Start processing the queued render jobs."));
  impl_->startButton->setObjectName("renderStartBtn");
  impl_->startButton->setFixedSize(236, 52);
  impl_->startButton->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/figma_media_play.svg")));
  {
    QPalette buttonPalette = impl_->startButton->palette();
    const QColor renderActionColor(226, 166, 47);
    const QColor renderActionText(25, 22, 17);
    buttonPalette.setColor(QPalette::Active, QPalette::Button, renderActionColor);
    buttonPalette.setColor(QPalette::Inactive, QPalette::Button, renderActionColor);
    buttonPalette.setColor(QPalette::Active, QPalette::ButtonText, renderActionText);
    buttonPalette.setColor(QPalette::Inactive, QPalette::ButtonText, renderActionText);
    buttonPalette.setColor(QPalette::Disabled, QPalette::Button, QColor(92, 72, 40));
    buttonPalette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(156, 139, 106));
    impl_->startButton->setAutoFillBackground(true);
    impl_->startButton->setPalette(buttonPalette);
  }
  
  auto* activityFrame = new QFrame();
  applySurfacePalette(activityFrame, managerSurface);
  activityFrame->setFrameShape(QFrame::NoFrame);
  activityFrame->setAutoFillBackground(true);
  {
    QPalette palette = activityFrame->palette();
    palette.setColor(QPalette::Window, managerSurface);
    palette.setColor(QPalette::Base, managerSurface);
    palette.setColor(QPalette::WindowText, QColor(theme.textColor));
    activityFrame->setPalette(palette);
  }
  auto* activityLayout = new QHBoxLayout(activityFrame);
  activityLayout->setContentsMargins(18, 10, 18, 10);
  auto* progressLayout = new QVBoxLayout();
  progressLayout->setSpacing(2);
  progressLayout->addWidget(impl_->summaryLabel);
  progressLayout->addWidget(impl_->totalProgressBar);
  impl_->statusLabel->setVisible(false);
  activityLayout->addLayout(progressLayout, 1);
  impl_->pauseButton = new RenderQueueActionButton(QStringLiteral("Pause"));
  impl_->cancelButton = new RenderQueueActionButton(QStringLiteral("Stop"));
  impl_->pauseButton->setFixedSize(150, 52);
  impl_->cancelButton->setFixedSize(92, 52);
  impl_->pauseButton->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/animationmenu_pause.svg")));
  impl_->cancelButton->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/figma_media_stop.svg")));
  impl_->pauseButton->setEnabled(false);
  impl_->cancelButton->setEnabled(false);
  impl_->pauseButton->action = [this]() {
    if (impl_ && impl_->service) impl_->service->pauseAllJobs();
  };
  impl_->cancelButton->action = [this]() {
    if (impl_ && impl_->service) impl_->service->cancelAllJobs();
  };
  activityLayout->addWidget(impl_->pauseButton);
  activityLayout->addWidget(impl_->cancelButton);
  activityLayout->addWidget(impl_->startButton);
  layout->addWidget(activityFrame);

  // Context Menu
  connect(impl_->jobListWidget, &QListWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
    int idx = impl_->selectedSourceIndex();
    if (idx < 0 || !impl_->service) return;
    QMenu menu(this);
    QString path = impl_->service->jobOutputPathAt(idx);
    auto* reveal = menu.addAction("Reveal in Explorer");
    auto* open = menu.addAction("Open File");
    auto* retry = menu.addAction("Retry Job");
    auto* retryFailedFrames = menu.addAction("Retry Detected Failed Frames");
    const auto detectedFailedFrames = impl_->service->detectFailedFrames(idx);
    retryFailedFrames->setEnabled(!detectedFailedFrames.isEmpty());
    menu.addSeparator();
    auto* copyPath = menu.addAction("Copy Path");
    const QPoint origin = impl_->jobListWidget->mapToGlobal(pos);
    int menuX = origin.x();
    int menuY = origin.y();
    Accessibility::adjustContextMenuPosition(menuX, menuY,
                                              menu.sizeHint().width());
    auto* act = menu.exec(QPoint(menuX, menuY));
    if (act == reveal) ArtifactCore::openInExplorer(path, true);
    else if (act == open) QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    else if (act == retry) {
      impl_->service->resetJobForRerun(idx);
      impl_->service->startRenderQueueAt(idx);
    }
    else if (act == retryFailedFrames) {
      impl_->service->rerenderAllDetectedFailedFrames(idx);
      impl_->service->startRenderQueueAt(idx);
    }
    else if (act == copyPath) QApplication::clipboard()->setText(path);
  });

  connect(impl_->jobListWidget, &QListWidget::currentRowChanged, this, [this](int row) {
    impl_->handleJobSelected();
    const int sourceIndex = (row >= 0 && row < impl_->visibleToSource.size())
        ? impl_->visibleToSource[row]
        : impl_->selectedSourceIndex();
    impl_->syncDetailEditorsFromJob(sourceIndex);
  });

  connect(impl_->outputSettingsButton, &QPushButton::clicked, this, [this]() {
    if (!impl_->service) {
      return;
    }
    const int index = impl_->selectedSourceIndex();
    if (index < 0 || index >= impl_->service->jobCount()) {
      return;
    }

    ArtifactRenderOutputSettingDialog dialog(this);
    QString outputFormat;
    QString codec;
    QString codecProfile;
    int width = 0;
    int height = 0;
    double fps = 0.0;
    int bitrateKbps = 0;
    impl_->service->jobOutputSettingsAt(index, &outputFormat, &codec, &codecProfile, &width, &height, &fps, &bitrateKbps);
    dialog.setOutputPath(impl_->service->jobOutputPathAt(index));
    dialog.setOutputFormat(outputFormat);
    dialog.setCodec(codec);
    dialog.setCodecProfile(codecProfile);
    dialog.setEncoderBackend(impl_->service->jobEncoderBackendAt(index));
    dialog.setRenderBackend(impl_->service->jobRenderBackendAt(index));
    dialog.setAlphaState(impl_->service->jobAlphaStateAt(index));
    dialog.setResolution(width, height);
    dialog.setFrameRate(fps);
    int startFrame = 0;
    int endFrame = 0;
    if (impl_->service->jobFrameRangeAt(index, &startFrame, &endFrame)) {
      dialog.setEstimatedFrameCount(endFrame > startFrame ? endFrame - startFrame : 0);
    }
    dialog.setBitrateKbps(bitrateKbps);
    dialog.setRateControlMode(
        impl_->service->jobRateControlModeAt(index) == ArtifactRenderJob::RateControlMode::Bitrate
            ? QStringLiteral("bitrate") : QStringLiteral("crf"));
    dialog.setCrf(impl_->service->jobCrfAt(index));
    dialog.setIncludeAudio(impl_->service->jobIntegratedRenderEnabledAt(index));
    dialog.setMultiChannelEnabled(impl_->service->jobMultiChannelEnabledAt(index));
    dialog.setMultiChannelChannels(impl_->service->jobMultiChannelChannelsAt(index));
    dialog.setDeepExportEnabled(impl_->service->jobDeepExportEnabledAt(index));
    dialog.setFramePadding(impl_->service->jobFramePaddingAt(index));
    dialog.setStartTimeCodeFrame(impl_->service->jobStartTimeCodeFrameAt(index), dialog.frameRate());
    dialog.setDropFrameEnabled(impl_->service->jobDropFrameAt(index));
    dialog.setBitDepth(impl_->service->jobBitDepthAt(index));
    dialog.setExrCompression(impl_->service->jobExrCompressionAt(index));
    dialog.setAudioCodec(impl_->service->jobAudioCodecAt(index));
    dialog.setAudioBitrateKbps(impl_->service->jobAudioBitrateKbpsAt(index));
    dialog.setAudioChannelMode(impl_->service->jobAudioChannelModeAt(index));
    dialog.setAudioSampleRate(impl_->service->jobAudioSampleRateAt(index));
    dialog.setAudioSourcePath(impl_->service->jobAudioSourcePathAt(index));
    // 前回このジョブ名で確定した出身形式が保存されていれば、それを初期値として表示する。
    if (impl_->presetStore_) {
      const QString presetKey =
          QStringLiteral("job/%1/").arg(impl_->service->jobNameAt(index));
      if (impl_->presetStore_->contains(presetKey + QStringLiteral("format"))) {
        dialog.setOutputFormat(impl_->presetStore_->valueString(
            presetKey + QStringLiteral("format"), outputFormat));
        dialog.setCodec(impl_->presetStore_->valueString(
            presetKey + QStringLiteral("codec"), codec));
        dialog.setCodecProfile(impl_->presetStore_->valueString(
            presetKey + QStringLiteral("codecProfile"), codecProfile));
        dialog.setResolution(
            static_cast<int>(impl_->presetStore_->valueInt64(
                presetKey + QStringLiteral("width"), width)),
            static_cast<int>(impl_->presetStore_->valueInt64(
                presetKey + QStringLiteral("height"), height)));
        dialog.setFrameRate(impl_->presetStore_->value(
                                presetKey + QStringLiteral("fps"), fps)
                                .toDouble());
        dialog.setBitrateKbps(static_cast<int>(
            impl_->presetStore_->valueInt64(
                presetKey + QStringLiteral("bitrateKbps"), bitrateKbps)));
      }
    }
    const auto preflight = impl_->service->preflightRenderQueueAt(index);
    dialog.setPreflightSummary(ArtifactRenderQueueService::formatPreflightSummary(preflight));
    dialog.setPreflightDetails(ArtifactRenderQueueService::formatPreflightDetails(preflight));

    if (dialog.exec() == QDialog::Accepted) {
      impl_->service->setJobOutputPathAt(index, dialog.outputPath());
      impl_->service->setJobOutputSettingsAt(
          index,
          dialog.outputFormat(),
          dialog.codec(),
          dialog.codecProfile(),
          dialog.outputWidth(),
          dialog.outputHeight(),
          dialog.frameRate(),
          dialog.bitrateKbps());
      impl_->service->setJobEncoderBackendAt(index, dialog.encoderBackend());
      impl_->service->setJobRateControlModeAt(
          index,
          dialog.rateControlMode() == QStringLiteral("bitrate")
              ? ArtifactRenderJob::RateControlMode::Bitrate
              : ArtifactRenderJob::RateControlMode::Crf);
      impl_->service->setJobCrfAt(index, dialog.crf());
      impl_->service->setJobRenderBackendAt(index, dialog.renderBackend());
      impl_->service->setJobAlphaStateAt(index, dialog.alphaState());
      impl_->service->setJobIntegratedRenderEnabledAt(index, dialog.includeAudio());
      impl_->service->setJobMultiChannelEnabledAt(index, dialog.multiChannelEnabled());
      impl_->service->setJobMultiChannelChannelsAt(index, dialog.multiChannelChannels());
      impl_->service->setJobDeepExportEnabledAt(index, dialog.deepExportEnabled());
      impl_->service->setJobFramePaddingAt(index, dialog.framePadding());
      impl_->service->setJobTimeCodeAt(index, dialog.startTimeCodeFrame(dialog.frameRate()),
                                       dialog.dropFrameEnabled());
      impl_->service->setJobBitDepthAt(index, dialog.bitDepth());
      impl_->service->setJobExrCompressionAt(index, dialog.exrCompression());
      impl_->service->setJobAudioCodecAt(index, dialog.audioCodec());
      impl_->service->setJobAudioBitrateKbpsAt(index, dialog.audioBitrateKbps());
      impl_->service->setJobAudioChannelModeAt(index, dialog.audioChannelMode());
      impl_->service->setJobAudioSampleRateAt(index, dialog.audioSampleRate());
      impl_->service->setJobAudioSourcePathAt(index, dialog.audioSourcePath());
      // 確定した出身形式をジョブ名キーで保存し、次回ダイアログ表示時の初期値にする。
      if (impl_->presetStore_) {
        const QString presetKey =
            QStringLiteral("job/%1/").arg(impl_->service->jobNameAt(index));
        impl_->presetStore_->setValue(presetKey + QStringLiteral("format"),
                                      dialog.outputFormat());
        impl_->presetStore_->setValue(presetKey + QStringLiteral("codec"),
                                      dialog.codec());
        impl_->presetStore_->setValue(presetKey + QStringLiteral("codecProfile"),
                                      dialog.codecProfile());
        impl_->presetStore_->setValue(presetKey + QStringLiteral("width"),
                                      dialog.outputWidth());
        impl_->presetStore_->setValue(presetKey + QStringLiteral("height"),
                                      dialog.outputHeight());
        impl_->presetStore_->setValue(presetKey + QStringLiteral("fps"),
                                      dialog.frameRate());
        impl_->presetStore_->setValue(presetKey + QStringLiteral("bitrateKbps"),
                                      dialog.bitrateKbps());
        impl_->presetStore_->sync();
      }
      impl_->syncJobsFromService();
      impl_->syncDetailEditorsFromJob(index);
    }
  });

  // Services
  if (impl_->service) {
    impl_->eventBusSubscriptions_.push_back(
        impl_->eventBus_.subscribe<RenderQueueChangedEvent>([this](const RenderQueueChangedEvent& event) {
          Q_UNUSED(event);
          if (!impl_) {
            return;
          }
          impl_->syncJobsFromService();
        }));
    impl_->eventBusSubscriptions_.push_back(
        impl_->eventBus_.subscribe<RenderQueueLogEvent>([this](const RenderQueueLogEvent& event) {
          if (!impl_) {
            return;
          }
          if (event.message.trimmed().isEmpty()) {
            return;
          }
          impl_->logServiceEvent(event.message, event.sourceIndex, event.alsoHistory);
        }));
    impl_->eventBusSubscriptions_.push_back(
        impl_->eventBus_.subscribe<RenderQueueServiceChangedEvent>(
            [this](const RenderQueueServiceChangedEvent &event) {
      if (!impl_ || !impl_->service) {
        return;
      }
      switch (event.kind) {
      case RenderQueueServiceChangeKind::JobAdded:
        impl_->postQueueChanged(QStringLiteral("Job added"));
        break;
      case RenderQueueServiceChangeKind::JobRemoved:
        impl_->progressStartedAtMsByJob.clear();
        impl_->postQueueChanged(QStringLiteral("Job removed"));
        break;
      case RenderQueueServiceChangeKind::JobUpdated:
        impl_->postQueueChanged(QStringLiteral("Job updated"));
        break;
      case RenderQueueServiceChangeKind::JobProgressChanged:
        if (event.index >= 0 &&
            event.index < static_cast<int>(impl_->jobs.size())) {
          const bool progressRolledBack =
              event.value < impl_->jobs[event.index].progress;
          if (impl_->progressStartedAtMsByJob.find(event.index) ==
                  impl_->progressStartedAtMsByJob.end() ||
              progressRolledBack) {
            impl_->progressStartedAtMsByJob[event.index] =
                impl_->progressClock_.elapsed();
          }
          impl_->jobs[event.index].progress = event.value;
          impl_->updateJobItemAtIndex(event.index);
          impl_->updateSummary();
        }
        break;
      case RenderQueueServiceChangeKind::JobStatusChanged: {
        const int index = event.index;
        const QString jobName = impl_->service->jobCompositionNameAt(index);
        const QString jobStatus = impl_->service->jobStatusAt(index);
        if (jobStatus == QStringLiteral("Rendering")) {
          impl_->progressStartedAtMsByJob[index] =
              impl_->progressClock_.elapsed();
        } else if (jobStatus == QStringLiteral("Completed") ||
                   jobStatus == QStringLiteral("Failed") ||
                   jobStatus == QStringLiteral("Canceled")) {
          impl_->progressStartedAtMsByJob.erase(index);
        }
        if (jobStatus == "Failed") {
          const QString error = impl_->service->jobErrorMessageAt(index);
          impl_->postHistoryMessage(
              QString("Job failed: %1%2")
                  .arg(jobName)
                  .arg(error.trimmed().isEmpty()
                           ? QString()
                           : QString(" | %1").arg(error)),
              index);
        } else if (jobStatus == "Completed") {
          impl_->postHistoryMessage(
              QString("Job completed: %1").arg(jobName), index);
        } else if (jobStatus == "Rendering") {
          impl_->postHistoryMessage(
              QString("Job started: %1").arg(jobName), index);
        } else {
          impl_->postHistoryMessage(
              QString("Job status -> %1: %2").arg(jobName, jobStatus),
              index, false);
        }
        impl_->postQueueChanged(QStringLiteral("Job status changed"));
        break;
      }
      case RenderQueueServiceChangeKind::QueueReordered:
        impl_->progressStartedAtMsByJob.clear();
        impl_->postQueueChanged(QStringLiteral("Queue reordered"));
        break;
      case RenderQueueServiceChangeKind::AllJobsCompleted:
#ifdef _WIN32
        ::MessageBeep(MB_OK);
#else
        QApplication::beep();
#endif
        impl_->postHistoryMessage(QStringLiteral("All jobs completed"));
        break;
      case RenderQueueServiceChangeKind::PreviewFrameReady: {
        const int jobIndex = event.index;
        const int frameNumber = event.value;
        QImage frame = impl_->service->lastRenderedFrame();
        if (!frame.isNull() && impl_->previewLabel) {
            const QPixmap pixmap = QPixmap::fromImage(frame);
            impl_->previewLabel->setPixmap(pixmap);
            impl_->previewLabel->setToolTip(QString("Job %1 | Frame %2").arg(jobIndex + 1).arg(frameNumber));
            if (impl_->jobListWidget && jobIndex >= 0) {
              for (int row = 0; row < impl_->jobListWidget->count(); ++row) {
                auto* item = impl_->jobListWidget->item(row);
                if (item->data(Qt::UserRole).toInt() != jobIndex) continue;
                if (auto* card = static_cast<RenderQueueJobCard*>(impl_->jobListWidget->itemWidget(item))) {
                  card->setPreview(pixmap);
                }
                break;
              }
            }
        }
        break;
      }
      case RenderQueueServiceChangeKind::AllJobsRemoved:
        break;
      }
    }));
  }

  auto addJobWithPresetChoice = [this, presetButton]() {
    if (!impl_->service) return;
    if (!RenderQueueManagerSupport::hasActiveComposition()) {
      QMessageBox::information(
          this, QStringLiteral("Render"),
          QStringLiteral("アクティブなコンポジションがありません。"));
      impl_->logUiEvent(
          QStringLiteral("Add composition skipped: no active composition"), false);
      return;
    }
    const int before = impl_->service->jobCount();
    // Preset reachability: pick a catalog preset in the selector widget
    // (closing the dialog without choosing = plain add).
    QString presetChoice;
    QString chosenPresetId;
    {
      QDialog presetDialog(this);
      presetDialog.setWindowTitle(QStringLiteral("Render Preset"));
      auto *presetLayout = new QVBoxLayout(&presetDialog);
      auto *selector = new ArtifactRenderQueuePresetSelector(&presetDialog);
      presetLayout->addWidget(selector);
      presetLayout->addWidget(new QLabel(
          QStringLiteral("Double-click a preset to confirm (close = default preset)."),
          &presetDialog));
      QObject::connect(
          selector, &ArtifactRenderQueuePresetSelector::presetsConfirmed,
          &presetDialog,
          [&presetDialog, &chosenPresetId](const QVector<QString> &ids) {
            if (!ids.isEmpty()) {
              chosenPresetId = ids.first();
            }
            presetDialog.accept();
          });
      if (presetDialog.exec() == QDialog::Accepted &&
          !chosenPresetId.isEmpty()) {
        if (const auto *preset =
                ArtifactRenderFormatPresetManager::instance().findPresetById(
                    chosenPresetId)) {
          presetChoice = preset->name;
        }
      }
    }
    bool addedWithPreset = false;
    if (!chosenPresetId.isEmpty()) {
      if (auto *projectService = ArtifactProjectService::instance()) {
        if (auto comp = projectService->currentComposition().lock()) {
          impl_->service->addRenderQueueWithPreset(
              comp->id(), comp->settings().compositionName().toQString(),
              chosenPresetId);
          addedWithPreset = true;
        }
      }
    }
    if (!addedWithPreset) {
      impl_->service->addRenderQueue();
    }
    if (impl_->service->jobCount() <= before) {
      QMessageBox::warning(this, QStringLiteral("Render"),
                           QStringLiteral("レンダーキューに追加できませんでした。"));
      impl_->logUiEvent(QStringLiteral("Add composition failed"), false);
      return;
    }
    if (addedWithPreset) {
      presetButton->setText(QStringLiteral("Preset:  %1").arg(presetChoice));
    }
    impl_->logUiEvent(QStringLiteral("Composition added to render queue"));
    impl_->syncJobsFromService();
  };
  connect(impl_->addButton, &QPushButton::clicked, this, addJobWithPresetChoice);
  connect(presetButton, &QToolButton::clicked, this, addJobWithPresetChoice);

  // Batch actions via ArtifactBatchRenderer
  connect(batchAllBtn, &QPushButton::clicked, this, [this]() {
    if (!RenderQueueManagerSupport::batchRendererAvailable()) return;
    const QString outDir = QFileDialog::getExistingDirectory(
        this, QStringLiteral("Batch Output Directory"), QDir::homePath());
    if (outDir.isEmpty()) return;
    const int count = RenderQueueManagerSupport::addAllCompositions(outDir);
    impl_->logUiEvent(QStringLiteral("Batch add all: %1 jobs").arg(count));
    impl_->syncJobsFromService();
    impl_->postQueueChanged(QStringLiteral("batch-all"));
  });

  connect(batchTmplBtn, &QPushButton::clicked, this, [this]() {
    if (!RenderQueueManagerSupport::batchRendererAvailable()) return;
    QString outputDirectory;
    if (!RenderQueueManagerSupport::hasBatchTemplates()) {
      outputDirectory = QFileDialog::getExistingDirectory(
          this, QStringLiteral("Select Output Directory"), QDir::homePath());
      if (outputDirectory.isEmpty()) return;
    }
    const auto result =
        RenderQueueManagerSupport::addUsingBatchTemplate(outputDirectory);
    if (!result.rendererAvailable) return;
    if (result.usedNamedTemplate) {
      impl_->logUiEvent(
          QStringLiteral("Batch template '%1': %2 jobs")
              .arg(result.templateName)
              .arg(result.jobCount));
    } else {
      impl_->logUiEvent(
          QStringLiteral("Batch default template: %1 jobs").arg(result.jobCount));
    }
    impl_->syncJobsFromService();
    impl_->postQueueChanged(QStringLiteral("batch-template"));
  });

  connect(impl_->removeButton, &QPushButton::clicked, this, [this]() {
    if (!impl_->service || !impl_->jobListWidget) return;
    QList<int> indices;
    for (int row = 0; row < impl_->jobListWidget->count(); ++row) {
      auto* item = impl_->jobListWidget->item(row);
      if (item && item->isSelected()) {
        indices.append(item->data(Qt::UserRole).toInt());
      }
    }
    if (indices.isEmpty()) {
      const int index = impl_->selectedSourceIndex();
      if (index >= 0) indices.append(index);
    }
    if (!indices.isEmpty()) {
      impl_->service->removeRenderQueuesAt(indices);
      impl_->syncJobsFromService();
      impl_->postQueueChanged(QStringLiteral("remove-jobs"));
    }
  });

  connect(impl_->duplicateButton, &QToolButton::clicked, this, [this]() {
    if (impl_->service) {
      const int index = impl_->selectedSourceIndex();
      if (index >= 0) {
        impl_->service->duplicateRenderQueueAt(index);
      }
    }
  });

  connect(impl_->applySettingsToSelectionButton, &QPushButton::clicked,
          this, [this]() {
    if (!impl_ || !impl_->service || !impl_->jobListWidget) return;
    const int sourceIndex = impl_->selectedSourceIndex();
    if (sourceIndex < 0 || sourceIndex >= impl_->service->jobCount()) return;

    QString outputFormat;
    QString codec;
    QString codecProfile;
    int width = 0;
    int height = 0;
    double fps = 0.0;
    int bitrateKbps = 0;
    if (!impl_->service->jobOutputSettingsAt(
            sourceIndex, &outputFormat, &codec, &codecProfile, &width,
            &height, &fps, &bitrateKbps)) {
      return;
    }
    const QString encoderBackend =
        impl_->service->jobEncoderBackendAt(sourceIndex);
    const QString renderBackend =
        impl_->service->jobRenderBackendAt(sourceIndex);
    const auto rateControlMode =
        impl_->service->jobRateControlModeAt(sourceIndex);
    const int crf = impl_->service->jobCrfAt(sourceIndex);

    int applied = 0;
    for (int row = 0; row < impl_->jobListWidget->count(); ++row) {
      auto *item = impl_->jobListWidget->item(row);
      if (!item || !item->isSelected()) continue;
      const int targetIndex = item->data(Qt::UserRole).toInt();
      if (targetIndex < 0 || targetIndex >= impl_->service->jobCount() ||
          targetIndex == sourceIndex) {
        continue;
      }
      impl_->service->setJobOutputSettingsAt(
          targetIndex, outputFormat, codec, codecProfile, width, height, fps,
          bitrateKbps);
      impl_->service->setJobEncoderBackendAt(targetIndex, encoderBackend);
      impl_->service->setJobRateControlModeAt(targetIndex, rateControlMode);
      impl_->service->setJobCrfAt(targetIndex, crf);
      impl_->service->setJobRenderBackendAt(targetIndex, renderBackend);
      ++applied;
    }
    if (applied > 0) {
      impl_->logUiEvent(QStringLiteral("Applied output settings to %1 jobs")
                            .arg(applied));
      impl_->syncJobsFromService();
      impl_->syncDetailEditorsFromJob(sourceIndex);
    }
  });

  connect(impl_->startButton, &QPushButton::clicked, this, [this]() {
    if (impl_->service) impl_->service->startAllJobs();
  });

  connect(impl_->clearHistoryButton, &QPushButton::clicked, this, [this]() {
    if (!impl_->historyListWidget) return;
    impl_->historyListWidget->clear();
    impl_->saveHistory();
  });

  connect(impl_->exportHistoryButton, &QPushButton::clicked, this, [this]() {
    if (!impl_->historyListWidget) return;
    const QString filePath = QFileDialog::getSaveFileName(
        this,
        "Export Render History",
        QDir(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation)
                 .isEmpty() ? QDir::homePath()
                            : QStandardPaths::writableLocation(QStandardPaths::DesktopLocation))
            .filePath("render_queue_history.log"),
        "Log Files (*.log *.txt);;All Files (*)");
    if (filePath.isEmpty()) return;
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
      QMessageBox::warning(this, "Export Failed", QString("Failed to open %1").arg(filePath));
      return;
    }
    QTextStream out(&file);
    for (int i = 0; i < impl_->historyListWidget->count(); ++i) {
      out << impl_->historyListWidget->item(i)->text() << '\n';
    }
  });

  impl_->syncJobsFromService();
  impl_->handleJobSelected();
 }

 RenderQueueManagerWidget::~RenderQueueManagerWidget() { delete impl_; }
 QSize RenderQueueManagerWidget::sizeHint() const { return QSize(800, 600); }
 void RenderQueueManagerWidget::setFloatingMode(bool f) { setWindowFlag(Qt::Window, f); show(); }
 void RenderQueueManagerWidget::showEvent(QShowEvent* e) { QWidget::showEvent(e); impl_->syncJobsFromService(); }
}
