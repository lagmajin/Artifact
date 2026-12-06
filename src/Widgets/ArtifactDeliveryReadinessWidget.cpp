module;
#include "../../include/Application/ArtifactStartupWidgetFactories.hpp"
#include <QAbstractItemView>
#include <QByteArray>
#include <QChar>
#include <QColor>
#include <QFocusEvent>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QModelIndex>
#include <QMouseEvent>
#include <QPalette>
#include <QPushButton>
#include <QShowEvent>
#include <QSplitter>
#include <QString>
#include <QStringList>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextBrowser>
#include <QVariant>
#include <QVBoxLayout>
#include <QHeaderView>
#include <QWidget>
#include <vector>

module Artifact.Widgets.DeliveryReadinessWidget;

import Artifact.Render.Queue.Service;
import Artifact.Service.Project;
import Core.Diagnostics.ProjectDiagnostic;
import Translation.Manager;
import Utils.Id;
import Widgets.Utils.CSS;

namespace Artifact {
namespace {

using ActionCallback = void (*)(void*, int);
using UpdateCallback = void (*)(void*);

class ReadinessActionButton final : public QPushButton {
public:
  ReadinessActionButton(const QString& text, QWidget* parent,
                        ActionCallback callback, void* context, int action)
      : QPushButton(text, parent), callback_(callback), context_(context),
        action_(action) {}

protected:
  void mouseReleaseEvent(QMouseEvent* event) override {
    const bool activate = rect().contains(event->pos());
    QPushButton::mouseReleaseEvent(event);
    if (activate && callback_) callback_(context_, action_);
  }

  void keyReleaseEvent(QKeyEvent* event) override {
    const bool activate = event->key() == Qt::Key_Space ||
                          event->key() == Qt::Key_Return ||
                          event->key() == Qt::Key_Enter;
    QPushButton::keyReleaseEvent(event);
    if (activate && callback_) callback_(context_, action_);
  }

private:
  ActionCallback callback_ = nullptr;
  void* context_ = nullptr;
  int action_ = 0;
};

class ReadinessSearchEdit final : public QLineEdit {
public:
  ReadinessSearchEdit(QWidget* parent, UpdateCallback callback, void* context)
      : QLineEdit(parent), callback_(callback), context_(context) {}

protected:
  void keyReleaseEvent(QKeyEvent* event) override {
    QLineEdit::keyReleaseEvent(event);
    notify();
  }

  void inputMethodEvent(QInputMethodEvent* event) override {
    QLineEdit::inputMethodEvent(event);
    notify();
  }

  void focusOutEvent(QFocusEvent* event) override {
    QLineEdit::focusOutEvent(event);
    notify();
  }

private:
  void notify() {
    if (callback_) callback_(context_);
  }

  UpdateCallback callback_ = nullptr;
  void* context_ = nullptr;
};

class ReadinessTable final : public QTableWidget {
public:
  ReadinessTable(int rows, int columns, QWidget* parent,
                 UpdateCallback callback, void* context)
      : QTableWidget(rows, columns, parent), callback_(callback),
        context_(context) {}

protected:
  void currentChanged(const QModelIndex& current,
                      const QModelIndex& previous) override {
    QTableWidget::currentChanged(current, previous);
    if (callback_) callback_(context_);
  }

private:
  UpdateCallback callback_ = nullptr;
  void* context_ = nullptr;
};

enum class ReadinessState { Blocked, Review, Ready };

enum ReadinessItemRole {
  JobIndexRole = Qt::UserRole,
  StateRole = Qt::UserRole + 1,
  SearchTextRole = Qt::UserRole + 2,
};

struct IssueCounts {
  int errors = 0;
  int warnings = 0;
  int info = 0;
};

QString text(const char* key, const char* fallback) {
  return TranslationManager::instance().tr(QString::fromLatin1(key),
                                            QString::fromUtf8(fallback));
}

void addCount(IssueCounts& counts,
              const ArtifactCore::ProjectDiagnostic& diagnostic) {
  if (diagnostic.isError()) ++counts.errors;
  else if (diagnostic.isWarning()) ++counts.warnings;
  else ++counts.info;
}

IssueCounts countDiagnostics(const ArtifactCore::DiagnosticResult& result) {
  IssueCounts counts;
  for (const auto& diagnostic : result.diagnostics()) addCount(counts, diagnostic);
  return counts;
}

IssueCounts countDiagnostics(
    const std::vector<ArtifactCore::ProjectDiagnostic>& diagnostics) {
  IssueCounts counts;
  for (const auto& diagnostic : diagnostics) addCount(counts, diagnostic);
  return counts;
}

QString issueCountText(const IssueCounts& counts) {
  return text("delivery_readiness.issue_counts",
              "%1 errors · %2 warnings · %3 info")
      .arg(counts.errors)
      .arg(counts.warnings)
      .arg(counts.info);
}

QString stateText(ReadinessState state) {
  switch (state) {
  case ReadinessState::Blocked:
    return text("delivery_readiness.blocked", "Blocked");
  case ReadinessState::Review:
    return text("delivery_readiness.review", "Review");
  case ReadinessState::Ready:
  default:
    return text("delivery_readiness.ready", "Ready");
  }
}

QColor stateColor(ReadinessState state, const ArtifactCore::DccStyleTheme& theme) {
  switch (state) {
  case ReadinessState::Blocked:
    return QColor(theme.buttonPressedColor);
  case ReadinessState::Review:
    return QColor(theme.buttonInfoColor);
  case ReadinessState::Ready:
  default:
    return QColor(theme.buttonSuccessColor);
  }
}

QString outputProfile(ArtifactRenderQueueService* queue, int index) {
  QString format;
  QString codec;
  QString codecProfile;
  int width = 0;
  int height = 0;
  double fps = 0.0;
  int bitrateKbps = 0;
  if (!queue->jobOutputSettingsAt(index, &format, &codec, &codecProfile,
                                  &width, &height, &fps, &bitrateKbps)) {
    return text("delivery_readiness.output_unavailable", "Output settings unavailable");
  }

  QString profile = format;
  if (!codec.isEmpty()) profile += QStringLiteral(" · ") + codec;
  if (!codecProfile.isEmpty()) profile += QStringLiteral(" / ") + codecProfile;
  profile += QStringLiteral(" · %1 × %2 · %3 fps")
                 .arg(width)
                 .arg(height)
                 .arg(fps, 0, 'f', 3);
  if (bitrateKbps > 0) {
    profile += QStringLiteral(" · %1 kbps").arg(bitrateKbps);
  }
  return profile;
}

} // namespace

class ArtifactDeliveryReadinessWidget::Impl {
public:
  QLabel* blockedValue = nullptr;
  QLabel* reviewValue = nullptr;
  QLabel* readyValue = nullptr;
  QLabel* issueValue = nullptr;
  QLabel* summaryLabel = nullptr;
  ReadinessSearchEdit* search = nullptr;
  ReadinessTable* table = nullptr;
  QTextBrowser* details = nullptr;
  ReadinessActionButton* filterButtons[4] = {};
  int activeFilter = 0;
  int totalJobs = 0;
};

ArtifactDeliveryReadinessWidget::ArtifactDeliveryReadinessWidget(QWidget* parent)
    : QWidget(parent), impl_(new Impl()) {
  setMinimumSize(760, 360);
  setAutoFillBackground(true);
  const auto& theme = ArtifactCore::currentDCCTheme();
  setPalette(ArtifactCore::buildDCCPalette(theme));

  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(10, 8, 10, 10);
  root->setSpacing(8);

  auto* titleRow = new QHBoxLayout();
  auto* title = new QLabel(text("delivery_readiness.title", "Delivery Readiness"), this);
  QFont titleFont = title->font();
  titleFont.setPointSize(titleFont.pointSize() + 2);
  titleFont.setBold(true);
  title->setFont(titleFont);
  titleRow->addWidget(title);
  titleRow->addStretch();
  auto* refreshButton = new ReadinessActionButton(
      text("delivery_readiness.refresh", "Refresh"), this,
      [](void* context, int) {
        static_cast<ArtifactDeliveryReadinessWidget*>(context)->refresh();
      }, this, 0);
  titleRow->addWidget(refreshButton);
  root->addLayout(titleRow);

  auto* summaryLayout = new QHBoxLayout();
  summaryLayout->setSpacing(6);
  const auto addSummaryCard = [this, summaryLayout](const QString& label,
                                                    QLabel** value) {
    auto* card = new QFrame(this);
    card->setFrameShape(QFrame::StyledPanel);
    card->setAutoFillBackground(true);
    QPalette cardPalette = card->palette();
    cardPalette.setColor(QPalette::Window,
                         QColor(ArtifactCore::currentDCCTheme().secondaryBackgroundColor));
    card->setPalette(cardPalette);
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(9, 6, 9, 6);
    layout->setSpacing(2);
    auto* caption = new QLabel(label, card);
    caption->setForegroundRole(QPalette::Mid);
    *value = new QLabel(QStringLiteral("0"), card);
    QFont valueFont = (*value)->font();
    valueFont.setPointSize(valueFont.pointSize() + 3);
    valueFont.setBold(true);
    (*value)->setFont(valueFont);
    layout->addWidget(caption);
    layout->addWidget(*value);
    summaryLayout->addWidget(card, 1);
  };
  addSummaryCard(text("delivery_readiness.blocked", "Blocked"),
                 &impl_->blockedValue);
  addSummaryCard(text("delivery_readiness.review", "Review"),
                 &impl_->reviewValue);
  addSummaryCard(text("delivery_readiness.ready", "Ready"),
                 &impl_->readyValue);
  addSummaryCard(text("delivery_readiness.project_checks", "Project checks"),
                 &impl_->issueValue);
  root->addLayout(summaryLayout);

  impl_->summaryLabel = new QLabel(this);
  impl_->summaryLabel->setForegroundRole(QPalette::Mid);
  root->addWidget(impl_->summaryLabel);

  auto* controls = new QHBoxLayout();
  impl_->search = new ReadinessSearchEdit(
      this,
      [](void* context) {
        static_cast<ArtifactDeliveryReadinessWidget*>(context)->applyFilters();
      },
      this);
  impl_->search->setPlaceholderText(
      text("delivery_readiness.search", "Search composition or output path"));
  impl_->search->setClearButtonEnabled(true);
  controls->addWidget(impl_->search, 1);
  const char* filterKeys[] = {"filter_all", "filter_blocked", "filter_review",
                              "filter_ready"};
  const char* filterFallbacks[] = {"All", "Blocked", "Review", "Ready"};
  for (int index = 0; index < 4; ++index) {
    impl_->filterButtons[index] = new ReadinessActionButton(
        text((QByteArray("delivery_readiness.") + filterKeys[index]).constData(),
             filterFallbacks[index]),
        this,
        [](void* context, int filter) {
          auto* widget = static_cast<ArtifactDeliveryReadinessWidget*>(context);
          widget->impl_->activeFilter = filter;
          for (int buttonIndex = 0; buttonIndex < 4; ++buttonIndex) {
            widget->impl_->filterButtons[buttonIndex]->setChecked(buttonIndex == filter);
          }
          widget->applyFilters();
        },
        this, index);
    impl_->filterButtons[index]->setCheckable(true);
    impl_->filterButtons[index]->setChecked(index == 0);
    controls->addWidget(impl_->filterButtons[index]);
  }
  root->addLayout(controls);

  auto* splitter = new QSplitter(Qt::Horizontal, this);
  impl_->table = new ReadinessTable(
      0, 5, splitter,
      [](void* context) {
        static_cast<ArtifactDeliveryReadinessWidget*>(context)->updateSelectedJob();
      },
      this);
  impl_->table->setHorizontalHeaderLabels({
      text("delivery_readiness.column_status", "Status"),
      text("delivery_readiness.column_composition", "Composition"),
      text("delivery_readiness.column_output", "Output profile"),
      text("delivery_readiness.column_project", "Project checks"),
      text("delivery_readiness.column_preflight", "Render preflight")});
  impl_->table->setSelectionBehavior(QAbstractItemView::SelectRows);
  impl_->table->setSelectionMode(QAbstractItemView::SingleSelection);
  impl_->table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  impl_->table->setAlternatingRowColors(true);
  impl_->table->verticalHeader()->hide();
  impl_->table->horizontalHeader()->setStretchLastSection(true);
  impl_->table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  impl_->table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
  impl_->table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
  impl_->table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
  splitter->addWidget(impl_->table);

  auto* detailsFrame = new QFrame(splitter);
  detailsFrame->setFrameShape(QFrame::StyledPanel);
  auto* detailsLayout = new QVBoxLayout(detailsFrame);
  detailsLayout->setContentsMargins(8, 8, 8, 8);
  auto* detailsTitle = new QLabel(
      text("delivery_readiness.details_title", "Delivery details"), detailsFrame);
  QFont detailsFont = detailsTitle->font();
  detailsFont.setBold(true);
  detailsTitle->setFont(detailsFont);
  detailsLayout->addWidget(detailsTitle);
  impl_->details = new QTextBrowser(detailsFrame);
  impl_->details->setOpenLinks(false);
  detailsLayout->addWidget(impl_->details, 1);
  splitter->addWidget(detailsFrame);
  splitter->setStretchFactor(0, 3);
  splitter->setStretchFactor(1, 2);
  root->addWidget(splitter, 1);

  impl_->details->setPlainText(text("delivery_readiness.select_job",
                                    "Select a render job to inspect its delivery checks."));
  refresh();
}

ArtifactDeliveryReadinessWidget::~ArtifactDeliveryReadinessWidget() {
  delete impl_;
  impl_ = nullptr;
}

void ArtifactDeliveryReadinessWidget::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  refresh();
}

void ArtifactDeliveryReadinessWidget::refresh() {
  rebuildRows();
}

void ArtifactDeliveryReadinessWidget::rebuildRows() {
  if (!impl_ || !impl_->table) return;
  auto* queue = ArtifactRenderQueueService::instance();
  auto* project = ArtifactProjectService::instance();
  const bool hasProject = project && project->hasProject();
  const auto projectDiagnostics = hasProject
      ? project->currentProjectDiagnostics()
      : std::vector<ArtifactCore::ProjectDiagnostic>{};
  const IssueCounts globalIssues = countDiagnostics(projectDiagnostics);
  const int jobCount = queue ? queue->jobCount() : 0;
  impl_->totalJobs = jobCount;

  int blockedCount = 0;
  int reviewCount = 0;
  int readyCount = 0;
  impl_->table->setUpdatesEnabled(false);
  impl_->table->setRowCount(0);

  for (int index = 0; index < jobCount; ++index) {
    const ArtifactCore::CompositionID compositionId = queue->jobCompositionIdAt(index);
    const QString compositionIdText = compositionId.toQString();
    QString compositionName = queue->jobCompositionNameAt(index);
    if (compositionName.isEmpty()) compositionName = queue->jobNameAt(index);

    const ArtifactCore::DiagnosticResult preflight =
        queue->preflightRenderQueueAt(index);
    const IssueCounts preflightIssues = countDiagnostics(preflight);
    IssueCounts compositionIssues;
    for (const auto& diagnostic : projectDiagnostics) {
      if (diagnostic.getSourceCompId() == compositionIdText) {
        addCount(compositionIssues, diagnostic);
      }
    }

    const int errors = preflightIssues.errors + compositionIssues.errors;
    const int warnings = preflightIssues.warnings + compositionIssues.warnings;
    const ReadinessState state = errors > 0
        ? ReadinessState::Blocked
        : warnings > 0 ? ReadinessState::Review : ReadinessState::Ready;
    if (state == ReadinessState::Blocked) ++blockedCount;
    else if (state == ReadinessState::Review) ++reviewCount;
    else ++readyCount;

    const QString profile = outputProfile(queue, index);
    const QString outputPath = queue->jobOutputPathAt(index);
    const QString searchHaystack = compositionName + QLatin1Char(' ') +
                                   profile + QLatin1Char(' ') + outputPath;
    const int row = impl_->table->rowCount();
    impl_->table->insertRow(row);
    auto* statusItem = new QTableWidgetItem(stateText(state));
    statusItem->setForeground(stateColor(state, ArtifactCore::currentDCCTheme()));
    statusItem->setData(JobIndexRole, index);
    statusItem->setData(StateRole, static_cast<int>(state));
    statusItem->setData(SearchTextRole, searchHaystack);
    impl_->table->setItem(row, 0, statusItem);
    impl_->table->setItem(row, 1, new QTableWidgetItem(compositionName));
    impl_->table->setItem(row, 2, new QTableWidgetItem(profile));
    impl_->table->setItem(row, 3,
                          new QTableWidgetItem(issueCountText(compositionIssues)));
    impl_->table->setItem(row, 4,
                          new QTableWidgetItem(issueCountText(preflightIssues)));
  }

  impl_->table->setUpdatesEnabled(true);
  impl_->blockedValue->setText(QString::number(blockedCount));
  impl_->reviewValue->setText(QString::number(reviewCount));
  impl_->readyValue->setText(QString::number(readyCount));
  impl_->issueValue->setText(QStringLiteral("%1 / %2")
                                 .arg(globalIssues.errors)
                                 .arg(globalIssues.warnings));
  impl_->issueValue->setToolTip(
      text("delivery_readiness.project_issues_tooltip",
           "%1 errors · %2 warnings · %3 info")
          .arg(globalIssues.errors)
          .arg(globalIssues.warnings)
          .arg(globalIssues.info));
  impl_->summaryLabel->setText(
      text("delivery_readiness.summary", "%1 jobs · %2 blocked · %3 review · %4 ready")
          .arg(jobCount)
          .arg(blockedCount)
          .arg(reviewCount)
          .arg(readyCount) + QStringLiteral("    ·    ") +
      text("delivery_readiness.project_issue_summary",
           "Project-wide checks: %1 errors · %2 warnings")
          .arg(globalIssues.errors)
          .arg(globalIssues.warnings));

  applyFilters();
}

void ArtifactDeliveryReadinessWidget::applyFilters() {
  if (!impl_ || !impl_->table || !impl_->details) return;
  if (impl_->totalJobs == 0) {
    impl_->details->setPlainText(text("delivery_readiness.empty_queue",
                                      "The render queue is empty."));
    return;
  }

  const QString searchText = impl_->search ? impl_->search->text().trimmed() : QString();
  int firstVisibleRow = -1;
  for (int row = 0; row < impl_->table->rowCount(); ++row) {
    auto* item = impl_->table->item(row, 0);
    if (!item) continue;
    const auto state = static_cast<ReadinessState>(item->data(StateRole).toInt());
    const QString rowSearchText = item->data(SearchTextRole).toString();
    const bool stateMatches = impl_->activeFilter == 0 ||
        (impl_->activeFilter == 1 && state == ReadinessState::Blocked) ||
        (impl_->activeFilter == 2 && state == ReadinessState::Review) ||
        (impl_->activeFilter == 3 && state == ReadinessState::Ready);
    const bool searchMatches = searchText.isEmpty() ||
        rowSearchText.contains(searchText, Qt::CaseInsensitive);
    const bool visible = stateMatches && searchMatches;
    impl_->table->setRowHidden(row, !visible);
    if (visible && firstVisibleRow < 0) firstVisibleRow = row;
  }

  if (firstVisibleRow < 0) {
    impl_->details->setPlainText(text("delivery_readiness.no_matches",
                                      "No jobs match the current search and filter."));
    return;
  }

  const int currentRow = impl_->table->currentRow();
  if (currentRow < 0 || impl_->table->isRowHidden(currentRow)) {
    impl_->table->setCurrentCell(firstVisibleRow, 0);
    return;
  }
  updateSelectedJob();
}

void ArtifactDeliveryReadinessWidget::updateSelectedJob() {
  if (!impl_ || !impl_->table || !impl_->details) return;
  const int row = impl_->table->currentRow();
  if (row < 0 || !impl_->table->item(row, 0)) return;

  auto* queue = ArtifactRenderQueueService::instance();
  if (!queue) return;
  const int jobIndex = impl_->table->item(row, 0)->data(JobIndexRole).toInt();
  if (jobIndex < 0 || jobIndex >= queue->jobCount()) return;

  const ArtifactCore::CompositionID compositionId = queue->jobCompositionIdAt(jobIndex);
  const QString compositionIdText = compositionId.toQString();
  QString compositionName = queue->jobCompositionNameAt(jobIndex);
  if (compositionName.isEmpty()) compositionName = queue->jobNameAt(jobIndex);
  const QString jobName = queue->jobNameAt(jobIndex);
  const QString outputPath = queue->jobOutputPathAt(jobIndex);
  const QString profile = outputProfile(queue, jobIndex);
  int startFrame = 0;
  int endFrame = 0;
  const bool hasFrameRange = queue->jobFrameRangeAt(jobIndex, &startFrame, &endFrame);
  const auto preflight = queue->preflightRenderQueueAt(jobIndex);
  const IssueCounts preflightIssues = countDiagnostics(preflight);
  auto* project = ArtifactProjectService::instance();
  const bool hasProject = project && project->hasProject();
  const auto projectDiagnostics = hasProject
      ? project->currentProjectDiagnostics()
      : std::vector<ArtifactCore::ProjectDiagnostic>{};

  QStringList lines;
  lines << text("delivery_readiness.detail_composition", "Composition: %1")
                .arg(compositionName)
        << text("delivery_readiness.detail_job", "Queue item: %1").arg(jobName)
        << text("delivery_readiness.detail_output", "Output: %1").arg(profile)
        << text("delivery_readiness.detail_path", "Output path: %1")
                .arg(outputPath.isEmpty()
                         ? text("delivery_readiness.output_unavailable",
                                "Output settings unavailable")
                         : outputPath);
  if (hasFrameRange) {
    lines << text("delivery_readiness.detail_frames", "Frames: %1–%2")
                  .arg(startFrame)
                  .arg(endFrame);
  }
  lines << text("delivery_readiness.detail_preflight", "Render preflight: %1")
                .arg(issueCountText(preflightIssues));

  const auto appendDiagnostic = [&lines](const ArtifactCore::ProjectDiagnostic& diagnostic) {
    QString severity;
    if (diagnostic.isError()) severity = text("delivery_readiness.error", "Error");
    else if (diagnostic.isWarning()) severity = text("delivery_readiness.warning", "Warning");
    else severity = text("delivery_readiness.info", "Info");
    lines << QStringLiteral("• %1: %2").arg(severity, diagnostic.getMessage());
  };

  lines << QString()
        << text("delivery_readiness.project_checks_heading", "Project checks");
  int matchingProjectIssues = 0;
  if (!hasProject) {
    lines << text("delivery_readiness.empty_project",
                  "Open a project to include project diagnostics.");
  } else {
    for (const auto& diagnostic : projectDiagnostics) {
      if (diagnostic.getSourceCompId() == compositionIdText) {
        appendDiagnostic(diagnostic);
        ++matchingProjectIssues;
      }
    }
    if (matchingProjectIssues == 0) {
      lines << text("delivery_readiness.no_issues",
                    "No project issues for this composition.");
    }
  }

  lines << QString()
        << text("delivery_readiness.preflight_heading", "Render preflight checks");
  if (preflight.diagnostics().empty()) {
    lines << text("delivery_readiness.no_issues", "No issues found.");
  } else {
    for (const auto& diagnostic : preflight.diagnostics()) appendDiagnostic(diagnostic);
  }
  impl_->details->setPlainText(lines.join(QLatin1Char('\n')));
}

} // namespace Artifact

extern "C++" QWidget* Artifact::StartupWidgetFactories::createDeliveryReadinessWidget(QWidget* parent)
{
  return new Artifact::ArtifactDeliveryReadinessWidget(parent);
}
