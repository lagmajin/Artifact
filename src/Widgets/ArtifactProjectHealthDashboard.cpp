module;
#include <utility>
#include <algorithm>
#include <QWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QLabel>
#include <QIcon>
#include <QBrush>
#include <QColor>
#include <QFont>
#include <QPixmap>
#include <QPainter>
#include <QPalette>
#include <QShowEvent>
#include <QStringList>
#include <QRegularExpression>
#include <QtSVG/QSvgRenderer>
#include <QHeaderView>
#include <QStyle>
#include <QTimer>
#include <QMessageBox>
#include <QApplication>
#include <QDesktopServices>
#include <QEvent>
#include <QFileInfo>
#include <QMouseEvent>
#include <QUrl>
#include <wobjectdefs.h>
#include <wobjectimpl.h>
#include <vector>

export module Artifact.Widgets.ProjectHealthDashboard;




import Artifact.Project;
import Utils.Id;
import Artifact.Project.Health;
import Artifact.Widgets.ProjectHealthSummary;
import Artifact.Service.Project;
import Widgets.AssetBrowser;
import Event.Bus;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Event.Project.Composition.Types;
import Core.Diagnostics.ProjectDiagnostic;
import Widgets.Utils.CSS;
import Utils.Path;

namespace Artifact {

namespace {
QString categoryText(ArtifactCore::DiagnosticCategory category)
{
    switch (category) {
    case ArtifactCore::DiagnosticCategory::Reference:
        return QStringLiteral("Reference");
    case ArtifactCore::DiagnosticCategory::Matte:
        return QStringLiteral("Matte");
    case ArtifactCore::DiagnosticCategory::CircularDep:
        return QStringLiteral("Circular");
    case ArtifactCore::DiagnosticCategory::Expression:
        return QStringLiteral("Expression");
    case ArtifactCore::DiagnosticCategory::Performance:
        return QStringLiteral("Performance");
    case ArtifactCore::DiagnosticCategory::File:
        return QStringLiteral("File");
    case ArtifactCore::DiagnosticCategory::Configuration:
        return QStringLiteral("Configuration");
    case ArtifactCore::DiagnosticCategory::Custom:
    default:
        return QStringLiteral("Custom");
    }
}

QString sourceLabelForDiagnostic(const ArtifactCore::ProjectDiagnostic& diag)
{
    const QString layerId = diag.getSourceLayerId().trimmed();
    if (!layerId.isEmpty()) {
        return QStringLiteral("Layer: %1").arg(layerId);
    }

    const QString compId = diag.getSourceCompId().trimmed();
    if (!compId.isEmpty()) {
        return QStringLiteral("Composition: %1").arg(compId);
    }

    const QString message = diag.getMessage().trimmed();
    if (message.startsWith(QStringLiteral("Missing asset file:"), Qt::CaseInsensitive)) {
        return QStringLiteral("Asset");
    }

    return QStringLiteral("Project");
}

QString assetPathFromDiagnostic(const ArtifactCore::ProjectDiagnostic& diag)
{
    static const QRegularExpression missingAssetPattern(
        QStringLiteral(R"(Missing asset file:\s*(.+)$)"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = missingAssetPattern.match(diag.getMessage().trimmed());
    if (!match.hasMatch()) {
        return {};
    }
    return match.captured(1).trimmed();
}

} // namespace

/**
 * @brief Artifact Project Health Dashboard
 * 
 * A standalone widget to visualize project health diagnostics detected by ArtifactProjectHealthChecker.
 */
export class ArtifactProjectHealthDashboard : public QWidget {
    W_OBJECT(ArtifactProjectHealthDashboard)

public:
    explicit ArtifactProjectHealthDashboard(ArtifactProject* project = nullptr, QWidget* parent = nullptr)
        : QWidget(parent), project_(project) 
    {
        setupUI();
        eventBusSubscriptions_.push_back(
            eventBus_.subscribe<ProjectChangedEvent>([this](const ProjectChangedEvent&) {
                QTimer::singleShot(0, this, [this]() {
                    refresh();
                });
            }));
        eventBusSubscriptions_.push_back(
            eventBus_.subscribe<CurrentCompositionChangedEvent>([this](const CurrentCompositionChangedEvent&) {
                QTimer::singleShot(0, this, [this]() {
                    refresh();
                });
            }));
        eventBusSubscriptions_.push_back(
            eventBus_.subscribe<LayerChangedEvent>([this](const LayerChangedEvent& event) {
            if (event.changeType == LayerChangedEvent::ChangeType::FrameReady) return;
                QTimer::singleShot(0, this, [this]() {
                    refresh();
                });
            }));
        if (project_) {
            refresh();
        }
    }

    void setProject(ArtifactProject* project) {
        project_ = project;
        refresh();
    }

    /**
     * @brief Run the health check and update the UI
     */
    void refresh() {
        if (!project_) {
            statusLabel_->setText(Artifact::projectHealthSummaryText(0, 0, 0, 0, false));
            applyStatusColor(QColor(ArtifactCore::currentDCCTheme().textColor).darker(130));
            diagnosticsTree_->clear();
            lastReport_ = {};
            return;
        }

        diagnosticsTree_->clear();
        std::vector<ArtifactCore::ProjectDiagnostic> diagnostics;
        if (ArtifactProjectService::instance()) {
            diagnostics = ArtifactProjectService::instance()->currentProjectDiagnostics();
            lastReport_ = {};
        } else {
            lastReport_ = ArtifactProjectHealthChecker::check(project_);
            diagnostics = convertProjectHealthReportToDiagnostics(lastReport_);
        }

        // Update overall status
        const bool hasErrors = std::any_of(diagnostics.begin(), diagnostics.end(),
                                           [](const auto& diagnostic) {
                                               return diagnostic.isError();
                                           });
        const bool hasWarnings = std::any_of(diagnostics.begin(), diagnostics.end(),
                                             [](const auto& diagnostic) {
                                                 return diagnostic.isWarning();
                                             });
        int errorCount = 0;
        int warningCount = 0;
        int infoCount = 0;
        for (const auto& diagnostic : diagnostics) {
            if (diagnostic.isError()) {
                ++errorCount;
            } else if (diagnostic.isWarning()) {
                ++warningCount;
            } else {
                ++infoCount;
            }
        }

        const QString summaryText =
            Artifact::projectHealthSummaryText(static_cast<int>(diagnostics.size()),
                                               errorCount,
                                               warningCount,
                                               infoCount,
                                               true);

        if (hasErrors) {
            statusLabel_->setText(summaryText);
            applyStatusColor(QColor(QStringLiteral("#F44336")));
        } else if (hasWarnings || (!ArtifactProjectService::instance() && !lastReport_.issues.isEmpty())) {
            statusLabel_->setText(summaryText);
            applyStatusColor(QColor(QStringLiteral("#FF9800")));
        } else {
            statusLabel_->setText(summaryText);
            applyStatusColor(QColor(QStringLiteral("#4CAF50")));
        }

        const bool canRepair = hasErrors || hasWarnings || (!ArtifactProjectService::instance() && !lastReport_.issues.isEmpty());

        // Add diagnostics to tree
        for (const auto& diagnostic : diagnostics) {
            auto item = new QTreeWidgetItem(diagnosticsTree_);
            
            // Set Icon based on severity
            QIcon icon;
            const auto severity = diagnostic.getSeverity();
            if (severity == ArtifactCore::DiagnosticSeverity::Error) {
                icon = loadHealthSeverityIcon(HealthIssueSeverity::Error);
                item->setForeground(0, QBrush(QColor(QStringLiteral("#F44336"))));
            } else if (severity == ArtifactCore::DiagnosticSeverity::Warning) {
                icon = loadHealthSeverityIcon(HealthIssueSeverity::Warning);
                item->setForeground(0, QBrush(QColor(QStringLiteral("#FF9800"))));
            } else {
                icon = loadHealthSeverityIcon(HealthIssueSeverity::Info);
                item->setForeground(0, QBrush(QColor(QStringLiteral("#4FA8FF"))));
            }
            item->setIcon(0, icon);
            
            item->setText(1, diagnostic.getMessage());
            item->setText(2, sourceLabelForDiagnostic(diagnostic));
            item->setText(3, categoryText(diagnostic.getCategory()));
            item->setData(0, Qt::UserRole, diagnostic.getId());
            item->setData(0, Qt::UserRole + 1, diagnostic.getSourceCompId());
            item->setData(0, Qt::UserRole + 2, diagnostic.getSourceLayerId());
            item->setData(0, Qt::UserRole + 3, assetPathFromDiagnostic(diagnostic));
            
            // Add tooltip for full message
            item->setToolTip(1, diagnostic.getDescription().isEmpty()
                                    ? diagnostic.getMessage()
                                    : diagnostic.getDescription());
            item->setToolTip(2, item->data(0, Qt::UserRole + 3).toString().isEmpty()
                                    ? QStringLiteral("Double-click to inspect")
                                    : item->data(0, Qt::UserRole + 3).toString());
        }

        diagnosticsTree_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
        diagnosticsTree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        diagnosticsTree_->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
        if (fixBtn_) {
            fixBtn_->setEnabled(canRepair);
        }
    }

    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        refresh();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == diagnosticsTree_ && event &&
            event->type() == QEvent::MouseButtonDblClick) {
            auto* mouseEvent = static_cast<QMouseEvent*>(event);
            if (mouseEvent) {
                inspectDiagnosticItem(
                    diagnosticsTree_->itemAt(mouseEvent->position().toPoint()));
            }
        }
        return QWidget::eventFilter(watched, event);
    }

private:
    void inspectDiagnosticItem(QTreeWidgetItem* item) {
        if (!item) {
            return;
        }

        const QString compositionId =
            item->data(0, Qt::UserRole + 1).toString().trimmed();
        const QString layerId =
            item->data(0, Qt::UserRole + 2).toString().trimmed();
        const QString assetPath =
            item->data(0, Qt::UserRole + 3).toString().trimmed();

        auto* service = ArtifactProjectService::instance();

        if (service && !compositionId.isEmpty()) {
            const auto result = service->changeCurrentComposition(
                CompositionID(compositionId));
            if (result.success && !layerId.isEmpty()) {
                service->selectLayer(LayerID(layerId));
            }
            if (result.success) {
                return;
            }
        }

        if (service && !layerId.isEmpty()) {
            service->selectLayer(LayerID(layerId));
            return;
        }

        if (assetPath.isEmpty()) {
            return;
        }

        for (QWidget* widget : QApplication::allWidgets()) {
            auto* assetBrowser = qobject_cast<ArtifactAssetBrowser*>(widget);
            if (!assetBrowser) {
                continue;
            }
            assetBrowser->selectAssetPaths({assetPath});
            assetBrowser->setFocus(Qt::OtherFocusReason);
            return;
        }

        const QFileInfo assetInfo(assetPath);
        if (assetInfo.exists()) {
            QDesktopServices::openUrl(
                QUrl::fromLocalFile(assetInfo.absolutePath()));
        }
    }

    QIcon loadHealthSeverityIcon(HealthIssueSeverity severity) const {
        QString relativePath;
        QStyle::StandardPixmap fallback = QStyle::SP_MessageBoxInformation;
        switch (severity) {
            case HealthIssueSeverity::Error:
                relativePath = QStringLiteral("MaterialVS/red/error.svg");
                fallback = QStyle::SP_MessageBoxCritical;
                break;
            case HealthIssueSeverity::Warning:
                relativePath = QStringLiteral("MaterialVS/yellow/warning.svg");
                fallback = QStyle::SP_MessageBoxWarning;
                break;
            case HealthIssueSeverity::Info:
            default:
                relativePath = QStringLiteral("MaterialVS/blue/info.svg");
                fallback = QStyle::SP_MessageBoxInformation;
                break;
        }

        auto tryLoadSvgIcon = [](const QString& path) -> QIcon {
            if (path.isEmpty()) return QIcon();
            if (path.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive)) {
                QSvgRenderer renderer(path);
                if (renderer.isValid()) {
                    QPixmap pixmap(16, 16);
                    pixmap.fill(Qt::transparent);
                    QPainter painter(&pixmap);
                    renderer.render(&painter);
                    painter.end();
                    if (!pixmap.isNull()) return QIcon(pixmap);
                }
                return QIcon();
            }
            return QIcon(path);
        };

        QIcon icon = tryLoadSvgIcon(ArtifactCore::resolveIconResourcePath(relativePath));
        if (!icon.isNull()) {
            return icon;
        }

        icon = tryLoadSvgIcon(ArtifactCore::resolveIconPath(relativePath));
        if (!icon.isNull()) {
            return icon;
        }

        return style()->standardIcon(fallback);
    }

    void setupUI() {
        const QColor background = QColor(ArtifactCore::currentDCCTheme().backgroundColor);
        const QColor surface = QColor(ArtifactCore::currentDCCTheme().secondaryBackgroundColor);
        const QColor text = QColor(ArtifactCore::currentDCCTheme().textColor);
        const QColor muted = text.darker(130);
        const QColor accent = QColor(ArtifactCore::currentDCCTheme().accentColor);

        auto mainLayout = new QVBoxLayout(this);
        mainLayout->setContentsMargins(15, 15, 15, 15);
        mainLayout->setSpacing(12);

        setAutoFillBackground(true);
        QPalette widgetPalette = palette();
        widgetPalette.setColor(QPalette::Window, background);
        widgetPalette.setColor(QPalette::WindowText, text);
        setPalette(widgetPalette);

        // Header Panel
        auto headerLayout = new QHBoxLayout();
        statusLabel_ = new QLabel("Scanning diagnostics...");
        {
            QFont f = statusLabel_->font();
            f.setBold(true);
            f.setPointSize(14);
            statusLabel_->setFont(f);
            QPalette pal = statusLabel_->palette();
            pal.setColor(QPalette::WindowText, muted);
            statusLabel_->setPalette(pal);
        }
        
        auto refreshBtn = new QPushButton("Rescan");
        refreshBtn->setFixedWidth(120);
        {
            QPalette pal = refreshBtn->palette();
            pal.setColor(QPalette::Button, surface);
            pal.setColor(QPalette::ButtonText, text);
            refreshBtn->setPalette(pal);
        }
        connect(refreshBtn, &QPushButton::clicked, this, &ArtifactProjectHealthDashboard::refresh);

        headerLayout->addWidget(statusLabel_);
        headerLayout->addStretch();
        headerLayout->addWidget(refreshBtn);
        mainLayout->addLayout(headerLayout);

        // Diagnostics Tree
        diagnosticsTree_ = new QTreeWidget();
        diagnosticsTree_->installEventFilter(this);
        QStringList headers = {"", "Message", "Source", "Category"};
        diagnosticsTree_->setHeaderLabels(headers);
        diagnosticsTree_->setColumnWidth(0, 30);
        diagnosticsTree_->setColumnWidth(2, 120);
        diagnosticsTree_->setColumnWidth(3, 100);
        diagnosticsTree_->setAlternatingRowColors(true);
        diagnosticsTree_->setIndentation(0);
        {
            QPalette pal = diagnosticsTree_->palette();
            pal.setColor(QPalette::Window, background);
            pal.setColor(QPalette::Base, surface);
            pal.setColor(QPalette::AlternateBase, background.darker(110));
            pal.setColor(QPalette::Text, text);
            pal.setColor(QPalette::WindowText, text);
            pal.setColor(QPalette::Highlight, accent);
            pal.setColor(QPalette::HighlightedText, QColor(QStringLiteral("#FFFFFF")));
            pal.setColor(QPalette::Button, surface);
            pal.setColor(QPalette::ButtonText, text);
            diagnosticsTree_->setPalette(pal);
        }
        mainLayout->addWidget(diagnosticsTree_);

        // Footer Actions
        auto footerLayout = new QHBoxLayout();
        fixBtn_ = new QPushButton("Auto Repair");
        fixBtn_->setEnabled(false);
        {
            QPalette pal = fixBtn_->palette();
            pal.setColor(QPalette::Button, accent);
            pal.setColor(QPalette::ButtonText, QColor(QStringLiteral("#FFFFFF")));
            fixBtn_->setPalette(pal);
        }
        connect(fixBtn_, &QPushButton::clicked, this, [this]() {
            if (!project_) return;
            AutoRepairOptions options;
            options.repairFrameRanges = true;
            options.normalizeCompositionRanges = true;
            options.removeMissingAssets = true;

            AutoRepairResult repaired = ArtifactProjectHealthChecker::checkAndRepair(project_, options);
            QMessageBox::information(this,
                                     "Project Auto Repair",
                                     QString("Fixed: %1\nSkipped: %2").arg(repaired.fixedCount).arg(repaired.skippedCount));
            refresh();
        });

        footerLayout->addStretch();
        footerLayout->addWidget(fixBtn_);
        mainLayout->addLayout(footerLayout);
    }

    void applyStatusColor(const QColor& color) {
        if (!statusLabel_) {
            return;
        }
        QFont f = statusLabel_->font();
        f.setBold(true);
        f.setPointSize(14);
        statusLabel_->setFont(f);
        QPalette pal = statusLabel_->palette();
        pal.setColor(QPalette::WindowText, color);
        statusLabel_->setPalette(pal);
    }

    ArtifactProject* project_ = nullptr;
    QTreeWidget* diagnosticsTree_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QPushButton* fixBtn_ = nullptr;
    ProjectHealthReport lastReport_;
    ArtifactCore::EventBus eventBus_ = ArtifactCore::globalEventBus();
    std::vector<ArtifactCore::EventBus::Subscription> eventBusSubscriptions_;
};

W_OBJECT_IMPL(ArtifactProjectHealthDashboard)

} // namespace Artifact

