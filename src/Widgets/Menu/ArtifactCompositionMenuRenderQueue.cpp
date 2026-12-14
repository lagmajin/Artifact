module;
#include <utility>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <QColor>
#include <QChar>
#include <QMenu>
#include <QAction>
#include <QDebug>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QComboBox>
#include <QCoreApplication>
#include <QEventLoop>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QMetaType>
#include <QPushButton>
#include <QProgressDialog>
#include <QPalette>
#include <QPair>
#include <QPointF>
#include <QRectF>
#include <QSet>
#include <QSpinBox>
#include <QSize>
#include <QStringList>
#include <QJsonObject>
#include <QVBoxLayout>
#include <QTimer>
#include <QVariant>
#include <QVariantMap>
#include <numeric>
#include <wobjectimpl.h>

#include "../../../include/Widgets/ArtifactMenuBarOpaqueAccess.hpp"
module Menu.Composition;

import Translation.Manager;
import Artifact.Service.Project;
import Artifact.Render.Queue.Service;
import Artifact.Widgets.RenderCenterWindow;
import Artifact.Layers.Selection.Manager;
import Artifact.Application.ProjectBundleIpc;
import Artifact.Composition.Abstract;
import Artifact.Layer.Composition;
import Artifact.Composition.InitParams;
import Artifact.Widgets.ArtifactPropertyWidget;
import Property.ExposedPropertyRegistry;
import Memory.SharedPtr;
import FloatColorPickerDialog;
import Artifact.Widgets.Dialog.FloatColorPickerHooks;
import Undo.UndoManager;
import Color.Float;
import Utils.Id;
import Artifact.LOD.Manager;
import Layer.Blend;
import Image.UploadConversion;

namespace Artifact {

namespace {

class CompositionSettingsResultButton final : public QPushButton {
public:
 CompositionSettingsResultButton(
     const QString& text, QDialog* dialog, int resultCode)
  : QPushButton(text, dialog), dialog_(dialog), resultCode_(resultCode) {}

protected:
 void nextCheckState() override
 {
  if (dialog_) {
   dialog_->done(resultCode_);
  }
 }

private:
 QDialog* dialog_ = nullptr;
 int resultCode_ = QDialog::Rejected;
};

constexpr int kBakeComponentSimulationResult = 1001;
constexpr int kClearComponentSimulationBakeResult = 1002;

ArtifactPropertyWidget* activePropertyWidget(QWidget* root)
{
 if (!root) {
  return nullptr;
 }
 const auto widgets = root->findChildren<ArtifactPropertyWidget*>();
 for (auto* widget : widgets) {
  if (widget && widget->isVisible() && widget->hasActiveExpressionTarget()) {
   return widget;
  }
 }
 return nullptr;
}

QVariant stateOverrideValueFromText(const QString& text,
                                    const QVariant& typeTemplate,
                                    bool* converted)
{
 if (converted) {
  *converted = false;
 }
 if (!typeTemplate.isValid()) {
  if (converted) {
   *converted = true;
  }
  return text;
 }
 if (typeTemplate.metaType().id() == QMetaType::Bool) {
  const QString normalized = text.trimmed().toLower();
  if (normalized == QStringLiteral("true") || normalized == QStringLiteral("1") ||
      normalized == QStringLiteral("on") || normalized == QStringLiteral("yes")) {
   if (converted) {
    *converted = true;
   }
   return true;
  }
  if (normalized == QStringLiteral("false") || normalized == QStringLiteral("0") ||
      normalized == QStringLiteral("off") || normalized == QStringLiteral("no")) {
   if (converted) {
    *converted = true;
   }
   return false;
  }
  return {};
 }
 QVariant value(text);
 const bool ok = value.convert(typeTemplate.metaType());
 if (converted) {
  *converted = ok;
 }
 return ok ? value : QVariant{};
}

QString aspectRatioLabel(const QSize& size)
{
 if (size.width() > 0 && size.height() > 0) {
  const int divisor = std::gcd(size.width(), size.height());
  if (divisor > 0) {
   return QStringLiteral("%1:%2")
    .arg(size.width() / divisor)
    .arg(size.height() / divisor);
  }
 }
 return QStringLiteral("custom");
}

ResponsiveLayoutVariant makeResponsiveVariant(const QString& id,
                                              const QString& name,
                                              const QSize& size,
                                              const QString& guidePreset)
{
 ResponsiveLayoutVariant variant;
 variant.variantId = id;
 variant.displayName = name;
 variant.baseSize = size.isValid() ? size : QSize(1920, 1080);
 variant.aspectRatio = variant.baseSize.height() > 0
  ? static_cast<qreal>(variant.baseSize.width()) /
    static_cast<qreal>(variant.baseSize.height())
  : 0.0;
 variant.safeArea = QRectF(0.0, 0.0, 1.0, 1.0);
 variant.contentAnchor = QPointF(0.5, 0.5);
 variant.layoutRules.insert(QStringLiteral("scaleMode"), QStringLiteral("fit"));
 variant.layoutRules.insert(QStringLiteral("cropMode"), QStringLiteral("none"));
 variant.layoutRules.insert(QStringLiteral("guidePreset"), guidePreset);
 variant.enabled = true;
 return variant;
}

QString responsiveVariantLabel(const ResponsiveLayoutVariant& variant)
{
 const QString name = variant.displayName.isEmpty() ? variant.variantId
                                                    : variant.displayName;
 const QString sizeLabel = variant.baseSize.isValid()
  ? QStringLiteral("%1x%2").arg(variant.baseSize.width()).arg(variant.baseSize.height())
  : QStringLiteral("custom");
 const QString ratioLabel = aspectRatioLabel(variant.baseSize);
 return QStringLiteral("%1  (%2, %3)").arg(name, sizeLabel, ratioLabel);
}

// uniqueCompositionStateId and ChangeCompositionStatesCommand are declared in
// the module interface, so their definitions have to live in the Artifact
// namespace and not inside the anonymous namespace above.
}  // namespace

class ArtifactCompositionMenu::Impl {
public:
 Impl(ArtifactCompositionMenu* menu, QWidget* mainWindow);
 ~Impl() = default;

 ArtifactCompositionMenu* menu_ = nullptr;
 QWidget* mainWindow_ = nullptr;
 QAction* createAction = nullptr;
 QMenu* presetMenu = nullptr;
 QAction* presetHdAction = nullptr;
 QAction* preset4kAction = nullptr;
 QAction* presetVerticalAction = nullptr;
 QAction* duplicateAction = nullptr;
 QAction* renameAction = nullptr;
 QAction* deleteAction = nullptr;
 QAction* settingsAction = nullptr;
 QAction* colorAction = nullptr;
 QAction* sendAction = nullptr;
 QAction* addToRenderQueueAction = nullptr;
 QAction* addCurrentFrameToRenderQueueAction = nullptr;
 QAction* addWorkAreaToRenderQueueAction = nullptr;
 QAction* addSelectedLayersToRenderQueueAction = nullptr;
 QAction* addSelectedCurrentFrameToRenderQueueAction = nullptr;
 QAction* addSelectedWorkAreaToRenderQueueAction = nullptr;
 QAction* advancedRenderQueueAction = nullptr;

 void showCreate();
 void createFromPreset(const ArtifactCompositionInitParams& params);
 void duplicateCurrent();
 void renameCurrent();
 void removeCurrent();
 void showSettings();
 void showColor();
 void sendCurrentComposition();
 void addCurrentToRenderQueue();
 void addCurrentFrameToRenderQueue();
 void addWorkAreaToRenderQueue();
 void addSelectedLayersToRenderQueue(int frameRangeMode = 0);
 void showAdvancedRenderQueue();
};

void ArtifactCompositionMenu::Impl::showColor()
{
 auto service = ArtifactProjectService::instance();
 if (auto comp = service->currentComposition().lock()) {
  ArtifactWidgets::FloatColorPicker picker(mainWindow_ ? mainWindow_ : menu_);
  picker.setWindowTitle(QStringLiteral("Background Color"));
  picker.setInitialColor(FloatColor(comp->backgroundColor().r(),
                                    comp->backgroundColor().g(),
                                    comp->backgroundColor().b(),
                                    comp->backgroundColor().a()));
  Artifact::configureFloatColorPicker(&picker, Artifact::ColorSelectionPurpose::Edit);
  if (picker.exec() == QDialog::Accepted) {
   const FloatColor picked = picker.getColor();
   comp->setBackGroundColor(
       FloatColor(picked.r(), picked.g(), picked.b(), picked.a()));
  }
 }
}

void ArtifactCompositionMenu::Impl::sendCurrentComposition()
{
 auto* service = ArtifactProjectService::instance();
 if (!service) {
  QMessageBox::warning(mainWindow_ ? mainWindow_ : menu_,
                       QStringLiteral("Composition"),
                       TranslationManager::instance().tr(QStringLiteral("dialog.composition.project_service_unavailable"), QStringLiteral("プロジェクトサービスが利用できません。")));
  return;
 }

 auto current = service->currentComposition().lock();
 if (!current) {
  QMessageBox::information(mainWindow_ ? mainWindow_ : menu_,
                          QStringLiteral("Composition"),
                          TranslationManager::instance().tr(QStringLiteral("dialog.composition.none_to_send"), QStringLiteral("送信するコンポジションがありません。")));
  return;
 }

 QJsonObject bundle;
 bundle[QStringLiteral("bundleKind")] = QStringLiteral("composition");
 bundle[QStringLiteral("bundleTitle")] = current->settings().compositionName().toQString();
 bundle[QStringLiteral("sourceProjectName")] = service->projectName().toQString();
 bundle[QStringLiteral("sourceCompositionId")] = current->id().toString();
 bundle[QStringLiteral("sourceCompositionName")] = current->settings().compositionName().toQString();
 bundle[QStringLiteral("composition")] = current->toJson().object();

 QString error;
 if (!sendProjectBundleToMainProject(bundle, &error)) {
  QMessageBox::warning(mainWindow_ ? mainWindow_ : menu_,
                       QStringLiteral("Send Bundle"),
                       error.isEmpty()
                           ? QStringLiteral("Failed to send the composition to the main project.")
                           : error);
 }
}

void ArtifactCompositionMenu::Impl::showAdvancedRenderQueue()
{
  auto* projectService = ArtifactProjectService::instance();
  const auto current = projectService ? projectService->currentComposition().lock()
                                      : ArtifactCompositionPtr{};
  auto* renderQueue = ArtifactRenderQueueService::instance();
  if (!current || !renderQueue) {
    QMessageBox::information(
        mainWindow_ ? mainWindow_ : menu_, QStringLiteral("Render Queue"),
        TranslationManager::instance().tr(QStringLiteral("dialog.composition.no_active"), QStringLiteral("アクティブなコンポジションがありません。")));
    return;
  }
  renderQueue->addRenderQueueForComposition(
      current->id(), current->settings().compositionName().toQString());

  QWidget* parent = mainWindow_ ? mainWindow_ : menu_;
  if (auto* existing = parent ? parent->findChild<ArtifactRenderCenterWindow*>(
                                   QStringLiteral("ArtifactRenderCenterWindow"))
                              : nullptr) {
    existing->present();
    return;
  }
  auto* window = new ArtifactRenderCenterWindow(parent);
  window->setAttribute(Qt::WA_DeleteOnClose);
  window->present();
}

void ArtifactCompositionMenu::Impl::addCurrentToRenderQueue()
{
 auto* service = ArtifactProjectService::instance();
 auto current = service ? service->currentComposition().lock()
                         : ArtifactCompositionPtr{};
 auto* renderQueue = ArtifactRenderQueueService::instance();
 if (!current || !renderQueue) {
  return;
 }
 renderQueue->addRenderQueueForComposition(
     current->id(), current->settings().compositionName().toQString());
}

void ArtifactCompositionMenu::Impl::addCurrentFrameToRenderQueue()
{
 auto* service = ArtifactProjectService::instance();
 auto current = service ? service->currentComposition().lock()
                         : ArtifactCompositionPtr{};
 auto* renderQueue = ArtifactRenderQueueService::instance();
 if (!current || !renderQueue) {
  return;
 }
 renderQueue->addRenderQueueForComposition(
     current->id(), current->settings().compositionName().toQString());
 const int jobIndex = renderQueue->jobCount() - 1;
 if (jobIndex < 0) {
  return;
 }
 const int frame = static_cast<int>(current->framePosition().framePosition());
 renderQueue->setJobFrameRangeAt(jobIndex, frame, frame);
 QVariantMap selective = renderQueue->jobSelectiveSettingsAt(jobIndex);
 selective.insert(QStringLiteral("frameRangeMode"), 4);
 renderQueue->setJobSelectiveSettingsAt(jobIndex, selective);
}

void ArtifactCompositionMenu::Impl::addWorkAreaToRenderQueue()
{
 auto* service = ArtifactProjectService::instance();
 auto current = service ? service->currentComposition().lock()
                         : ArtifactCompositionPtr{};
 auto* renderQueue = ArtifactRenderQueueService::instance();
 if (!current || !renderQueue) {
  return;
 }
 renderQueue->addRenderQueueForComposition(
     current->id(), current->settings().compositionName().toQString());
 const int jobIndex = renderQueue->jobCount() - 1;
 if (jobIndex < 0) {
  return;
 }
 const auto range = current->workAreaRange();
 renderQueue->setJobFrameRangeAt(jobIndex,
                                 static_cast<int>(range.start()),
                                 static_cast<int>(range.end()));
 QVariantMap selective = renderQueue->jobSelectiveSettingsAt(jobIndex);
 selective.insert(QStringLiteral("frameRangeMode"), 1);
 renderQueue->setJobSelectiveSettingsAt(jobIndex, selective);
}

void ArtifactCompositionMenu::Impl::addSelectedLayersToRenderQueue(
    const int frameRangeMode)
{
 auto* service = ArtifactProjectService::instance();
 auto current = service ? service->currentComposition().lock()
                         : ArtifactCompositionPtr{};
 auto* renderQueue = ArtifactRenderQueueService::instance();
 auto* selection = ArtifactLayerSelectionManager::instance();
 if (!current || !renderQueue || !selection) {
  return;
 }
 const auto selectedLayers = selection->selectedLayersInOrder();
 if (selectedLayers.isEmpty()) {
  return;
 }
 QStringList whitelist;
 for (const auto& layer : selectedLayers) {
  if (layer) {
   whitelist.append(layer->id().toString());
  }
 }
 if (whitelist.isEmpty()) {
  return;
 }
 renderQueue->addRenderQueueForComposition(
     current->id(), current->settings().compositionName().toQString());
 const int jobIndex = renderQueue->jobCount() - 1;
 if (jobIndex < 0) {
  return;
 }
 QVariantMap selective = renderQueue->jobSelectiveSettingsAt(jobIndex);
 selective.insert(QStringLiteral("layerFilterMode"), 4);
 selective.insert(QStringLiteral("layerWhitelist"), whitelist);
 selective.insert(QStringLiteral("layerBlacklist"), QStringList{});
 selective.insert(QStringLiteral("frameRangeMode"), frameRangeMode);
 if (frameRangeMode == 4) {
  const int frame = static_cast<int>(current->framePosition().framePosition());
  renderQueue->setJobFrameRangeAt(jobIndex, frame, frame);
 } else if (frameRangeMode == 1) {
  const auto range = current->workAreaRange();
  renderQueue->setJobFrameRangeAt(jobIndex,
                                  static_cast<int>(range.start()),
                                  static_cast<int>(range.end()));
 }
 renderQueue->setJobSelectiveSettingsAt(jobIndex, selective);
}

} // namespace Artifact
