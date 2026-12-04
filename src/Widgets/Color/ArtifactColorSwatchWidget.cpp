module;
#include <utility>
#include <QListWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QFrame>
#include <QPalette>
#include <QColor>
#include <QFileDialog>
#include <QIcon>
#include <QPixmap>
#include <QPainter>
#include <QModelIndex>
#include <QToolTip>
#include <QDialog>
#include <QEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include <wobjectimpl.h>

module Artifact.Widgets.ColorSwatchWidget;

import Color.Swatch;
import Color.Float;
import Artifact.Event.Color.Types;
import Event.Bus;
import Core.ArtifactString;
import Artifact.Widgets.ColorSwatchDialog;

namespace Artifact {

W_OBJECT_IMPL(ArtifactColorSwatchWidget)

class ArtifactColorSwatchWidget::Impl {
public:
    ArtifactCore::ColorSwatch swatch;
    ArtifactCore::EventBus eventBus_ = ArtifactCore::globalEventBus();
    QListWidget* listWidget = nullptr;
    QPushButton* btnLoad = nullptr;
    QPushButton* btnSave = nullptr;
    QPushButton* btnClear = nullptr;
    QPushButton* btnOpenDialog = nullptr;

    Impl() : swatch("New Palette") {}
};

ArtifactColorSwatchWidget::ArtifactColorSwatchWidget(QWidget* parent)
    : QWidget(parent), impl_(std::unique_ptr<Impl>(new Impl())) {
    setAccessibleName(QStringLiteral("Color swatch widget"));
    setAccessibleDescription(QStringLiteral("Select, import, export, or clear colors in the current palette"));
    
    // UI Setup
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(4, 4, 4, 4);
    mainLayout->setSpacing(4);

    // Grid View
    impl_->listWidget = new QListWidget(this);
    impl_->listWidget->setAccessibleName(QStringLiteral("Color swatches"));
    impl_->listWidget->setAccessibleDescription(QStringLiteral("Select a color swatch from the current palette"));
    impl_->listWidget->setViewMode(QListView::IconMode);
    impl_->listWidget->setResizeMode(QListView::Adjust);
    impl_->listWidget->setSpacing(4);
    impl_->listWidget->setWrapping(true);
    impl_->listWidget->setIconSize(QSize(32, 32));
    impl_->listWidget->setMovement(QListView::Static);
    impl_->listWidget->setSelectionMode(QAbstractItemView::SingleSelection);
    impl_->listWidget->setFrameShape(QFrame::StyledPanel);
    impl_->listWidget->setFrameShadow(QFrame::Sunken);
    impl_->listWidget->setLineWidth(1);
    QPalette swatchPalette = impl_->listWidget->palette();
    swatchPalette.setColor(QPalette::Base, QColor(43, 43, 43));
    swatchPalette.setColor(QPalette::Window, QColor(43, 43, 43));
    swatchPalette.setColor(QPalette::Highlight, QColor(0, 120, 215));
    swatchPalette.setColor(QPalette::HighlightedText, Qt::white);
    impl_->listWidget->setPalette(swatchPalette);
    impl_->listWidget->viewport()->setPalette(swatchPalette);
    
    mainLayout->addWidget(impl_->listWidget);

    // Toolbar
    auto* toolLayout = new QHBoxLayout();
    impl_->btnLoad = new QPushButton("Import .gpl", this);
    impl_->btnSave = new QPushButton("Export .gpl", this);
    impl_->btnClear = new QPushButton("Clear", this);
    impl_->btnOpenDialog = new QPushButton("Swatches…", this);
    impl_->btnLoad->setAccessibleName(QStringLiteral("Import GPL palette"));
    impl_->btnLoad->setAccessibleDescription(QStringLiteral("Import colors from a GIMP palette file"));
    impl_->btnSave->setAccessibleName(QStringLiteral("Export GPL palette"));
    impl_->btnSave->setAccessibleDescription(QStringLiteral("Export the current colors as a GIMP palette file"));
    impl_->btnClear->setAccessibleName(QStringLiteral("Clear color palette"));
    impl_->btnClear->setAccessibleDescription(QStringLiteral("Remove all colors from the current palette"));
    impl_->btnOpenDialog->setAccessibleName(QStringLiteral("Open color swatch dialog"));
    impl_->btnOpenDialog->setAccessibleDescription(QStringLiteral("Choose a color from the categorized swatch dialog and add it to the current palette"));

    toolLayout->addWidget(impl_->btnLoad);
    toolLayout->addWidget(impl_->btnSave);
    toolLayout->addWidget(impl_->btnClear);
    toolLayout->addWidget(impl_->btnOpenDialog);
    mainLayout->addLayout(toolLayout);

    // Signals
    connect(impl_->btnLoad, &QPushButton::clicked, this, &ArtifactColorSwatchWidget::onLoadGPL);
    connect(impl_->btnSave, &QPushButton::clicked, this, &ArtifactColorSwatchWidget::onSaveGPL);
    connect(impl_->btnClear, &QPushButton::clicked, this, &ArtifactColorSwatchWidget::onClear);
    impl_->btnOpenDialog->installEventFilter(this);
    
    connect(impl_->listWidget, &QListWidget::itemClicked, [this](QListWidgetItem* item) {
        if (!item) return;
        int idx = impl_->listWidget->row(item);
        if (idx >= 0 && idx < (int)impl_->swatch.count()) {
            const auto &entry = impl_->swatch.at(idx);
            impl_->eventBus_.post<ColorSwatchSelectedEvent>(ColorSwatchSelectedEvent{entry.color.r(), entry.color.g(), entry.color.b(), entry.color.a()});
        }
    });

}

ArtifactColorSwatchWidget::~ArtifactColorSwatchWidget() = default;

bool ArtifactColorSwatchWidget::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == impl_->btnOpenDialog && event) {
        const bool activateMouse = event->type() == QEvent::MouseButtonRelease &&
                                   static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton;
        const bool activateKeyboard = event->type() == QEvent::KeyPress &&
                                      (static_cast<QKeyEvent*>(event)->key() == Qt::Key_Return ||
                                       static_cast<QKeyEvent*>(event)->key() == Qt::Key_Enter ||
                                       static_cast<QKeyEvent*>(event)->key() == Qt::Key_Space);
        if (activateMouse || activateKeyboard) {
            ColorSwatchDialog dialog(this);
            if (dialog.exec() == QDialog::Accepted) {
                impl_->swatch.addColor(dialog.selectedColor(), ArtifactCore::String("Selected Color"));
                updateListView();
                impl_->eventBus_.post<ColorSwatchChangedEvent>(ColorSwatchChangedEvent{});
            }
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ArtifactColorSwatchWidget::setSwatch(const ArtifactCore::ColorSwatch& sw) {
    impl_->swatch = sw;
    updateListView();
    impl_->eventBus_.post<ColorSwatchChangedEvent>(ColorSwatchChangedEvent{});
}

const ArtifactCore::ColorSwatch& ArtifactColorSwatchWidget::getSwatch() const {
    return impl_->swatch;
}

void ArtifactColorSwatchWidget::updateListView() {
    impl_->listWidget->clear();
    for (size_t i = 0; i < impl_->swatch.count(); ++i) {
        const auto& entry = impl_->swatch.at(i);
        
        QPixmap pix(32, 32);
        pix.fill(QColor::fromRgbF(entry.color.r(), entry.color.g(), entry.color.b(), entry.color.a()));
        
        QPainter p(&pix);
        p.setPen(QColor(40, 40, 40));
        p.drawRect(0, 0, 31, 31);
        p.end();

        auto* item = new QListWidgetItem(QIcon(pix), "", impl_->listWidget);
        item->setSizeHint(QSize(36, 36));
        if (!entry.name.isEmpty()) {
            item->setToolTip(QString::fromStdString(ArtifactCore::toStdString(entry.name)));
        } else {
            item->setToolTip(QString("R: %1, G: %2, B: %3").arg(entry.color.r()).arg(entry.color.g()).arg(entry.color.b()));
        }
    }
}

void ArtifactColorSwatchWidget::onLoadGPL() {
    QString path = QFileDialog::getOpenFileName(this, "Import GIMP Palette", "", "Palettes (*.gpl);;All Files (*.*)");
    if (!path.isEmpty()) {
        if (impl_->swatch.importGPL(path.toStdString())) {
            updateListView();
            impl_->eventBus_.post<ColorSwatchChangedEvent>(ColorSwatchChangedEvent{});
        }
    }
}

void ArtifactColorSwatchWidget::onSaveGPL() {
     QString path = QFileDialog::getSaveFileName(this, "Export GIMP Palette", "", "Palettes (*.gpl);;All Files (*.*)");
    if (!path.isEmpty()) {
        if (!path.endsWith(".gpl", Qt::CaseInsensitive)) path += ".gpl";
        impl_->swatch.exportGPL(path.toStdString());
    }
}

void ArtifactColorSwatchWidget::onClear() {
    impl_->swatch.clear();
    updateListView();
    impl_->eventBus_.post<ColorSwatchChangedEvent>(ColorSwatchChangedEvent{});
}

void ArtifactColorSwatchWidget::onColorDoubleClicked(const QModelIndex& index) {
    // 将来的にはここで色編集ダイアログを開くなどの処理
}

} // namespace Artifact

//#include <moc_ArtifactColorSwatchWidget.cpp>
