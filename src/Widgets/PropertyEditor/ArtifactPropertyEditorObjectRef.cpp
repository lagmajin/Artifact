module;
#include <QDialog>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMimeData>
#include <QPushButton>
#include <QDropEvent>
#include <QSignalBlocker>
#include <QVariant>
#include <QWidget>
#include <memory>
#include <utility>

module Artifact.Widgets.PropertyEditor;

import Property.Abstract;
import Utils.Id;
import Artifact.Widgets.RelativeSpinBox;
import Artifact.Widgets.ObjectPicker;
import Artifact.Service.Project;

namespace Artifact {
using namespace detail;

ArtifactObjectReferencePropertyEditor::ArtifactObjectReferencePropertyEditor(
    const ArtifactCore::AbstractProperty &property, QWidget *parent)
    : ArtifactAbstractPropertyEditor(parent) {
  Q_UNUSED(property);
  setAcceptDrops(true);
  setAccessibleName(QStringLiteral("Object reference property editor"));
  setAccessibleDescription(QStringLiteral("Choose or clear the object referenced by this property"));

  referenceWidget_ = new QWidget(this);
  auto *layout = new QHBoxLayout(referenceWidget_);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(6);

  auto *caption = new QLabel(QStringLiteral("Object Reference"), referenceWidget_);
  caption->setAccessibleName(QStringLiteral("Object reference label"));
  valueLabel_ = new QLabel(referenceWidget_);
  valueLabel_->setAccessibleName(QStringLiteral("Referenced object"));
  valueLabel_->setAccessibleDescription(QStringLiteral("Current object reference"));
  pickButton_ = new PropertyCallbackButton(QStringLiteral("Pick"), referenceWidget_);
  pickButton_->setAccessibleName(QStringLiteral("Pick object reference"));
  pickButton_->setAccessibleDescription(QStringLiteral("Choose an object to reference"));
  clearButton_ = new PropertyCallbackButton(QStringLiteral("Clear"), referenceWidget_);
  clearButton_->setAccessibleName(QStringLiteral("Clear object reference"));
  clearButton_->setAccessibleDescription(QStringLiteral("Remove the current object reference"));

  layout->addWidget(caption, 0);
  layout->addWidget(valueLabel_, 1);
  layout->addWidget(pickButton_, 0);
  layout->addWidget(clearButton_, 0);

  auto *outer = new QHBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->addWidget(referenceWidget_);

  static_cast<PropertyCallbackButton *>(pickButton_)->setCallback(
      [this]() { onReferencePicked(); });
  static_cast<PropertyCallbackButton *>(clearButton_)->setCallback(
      [this]() { onReferenceChanged(-1); });

  clearButton_->setEnabled(false);
  updateReferenceDisplay();
}

QVariant ArtifactObjectReferencePropertyEditor::value() const {
  return QVariant::fromValue<qint64>(currentId_);
}

void ArtifactObjectReferencePropertyEditor::setValueFromVariant(
    const QVariant &value) {
  if (value.canConvert<qint64>()) {
    currentId_ = value.toLongLong();
  } else {
    currentId_ = -1;
  }
  updateReferenceDisplay();
}

void ArtifactObjectReferencePropertyEditor::onReferencePicked() {
  ArtifactObjectPickerDialog dialog(this);
  dialog.setCurrentSelectionId(currentId_ < 0
                                   ? ArtifactCore::Id::Nil()
                                   : ArtifactCore::Id(QString::number(currentId_)));
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }

  const QString selectedIdText = dialog.selectedId().toString();
  bool ok = false;
  const qint64 selectedId = selectedIdText.toLongLong(&ok);
  if (!ok) {
    onReferenceChanged(static_cast<qint64>(qHash(selectedIdText)));
    return;
  }

  onReferenceChanged(selectedId);
}

void ArtifactObjectReferencePropertyEditor::onReferenceChanged(qint64 newId) {
  currentId_ = newId;
  updateReferenceDisplay();
  commitValue(value());
}

void ArtifactObjectReferencePropertyEditor::updateReferenceDisplay() {
  if (!valueLabel_) {
    return;
  }

  if (currentId_ < 0) {
    valueLabel_->setText(QStringLiteral("None"));
    if (clearButton_) {
      clearButton_->setEnabled(false);
    }
    return;
  }

  QString displayText = QString::number(currentId_);
  auto *service = ArtifactProjectService::instance();
  if (service) {
    auto composition = service->currentComposition().lock();
    if (composition) {
      const auto layer = composition->layerById(
          ArtifactCore::LayerID(ArtifactCore::Id(QString::number(currentId_))));
      if (layer) {
        displayText = QStringLiteral("%1 (%2)")
                          .arg(layer->layerName(), QString::number(currentId_));
      }
    }
  }

  valueLabel_->setText(displayText);
  if (clearButton_) {
    clearButton_->setEnabled(true);
  }
}

void ArtifactObjectReferencePropertyEditor::dragEnterEvent(QDragEnterEvent* event) {
  if (event && event->mimeData() &&
      event->mimeData()->hasFormat(
          QStringLiteral("application/x-artifact-expression-reference"))) {
    event->acceptProposedAction();
    return;
  }
  ArtifactAbstractPropertyEditor::dragEnterEvent(event);
}

void ArtifactObjectReferencePropertyEditor::dropEvent(QDropEvent* event) {
  if (event && event->mimeData() &&
      event->mimeData()->hasFormat(
          QStringLiteral("application/x-artifact-expression-reference"))) {
    bool ok = false;
    const qint64 id = QString::fromUtf8(event->mimeData()->data(
        QStringLiteral("application/x-artifact-expression-reference")))
                          .trimmed()
                          .toLongLong(&ok);
    if (ok) {
      onReferenceChanged(id);
      event->acceptProposedAction();
      return;
    }
  }
  ArtifactAbstractPropertyEditor::dropEvent(event);
}
} // namespace Artifact
