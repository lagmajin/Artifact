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
import Artifact.Layers.Selection.Manager;
import Artifact.Application.ProjectBundleIpc;
import Artifact.Composition.Abstract;
import Artifact.Layer.Composition;
import Artifact.Composition.InitParams;
import Artifact.Widgets.ArtifactPropertyWidget;
import Property.ExposedPropertyRegistry;
import Memory.SharedPtr;
import Dialog.Composition;
import Artifact.Widgets.AppDialogs;
import Undo.UndoManager;
import UI.ShortcutBindings;
import Color.Float;
import Frame.Position;
import Utils.Id;
import Artifact.LOD.Manager;
import Layer.Blend;
import Image.UploadConversion;
import Artifact.Project.Items;
import Frame.Range;
import Utils.Path;
import Utils.String.UniString;

namespace Artifact {
using namespace ArtifactCore;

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

W_OBJECT_IMPL(ArtifactCompositionMenu)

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

ArtifactCompositionMenu::Impl::Impl(ArtifactCompositionMenu* menu, QWidget* mainWindow)
 : menu_(menu), mainWindow_(mainWindow)
{
  createAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.composition.new_composition_n"), QStringLiteral("新規コンポジション(&N)...")));
  createAction->setShortcut(ShortcutBindings::instance().shortcut(ShortcutId::CompositionCreate));
  createAction->setIcon(QIcon(resolveIconPath("Studio/compositionmenu_new.svg")));
  createAction->setToolTip(QStringLiteral("New Composition"));
  createAction->setStatusTip(QStringLiteral("Create a new composition"));

  presetMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.composition.create_from_preset"), QStringLiteral("プリセットから作成(&P)")), menu);
  presetMenu->setIcon(QIcon(resolveIconPath("Studio/compositionmenu_presets.svg")));
  presetMenu->setAccessibleName(QStringLiteral("Create from preset"));
  presetMenu->setAccessibleDescription(QStringLiteral("Create a composition from a resolution preset"));
  presetHdAction = presetMenu->addAction("HD 1080p 30fps");
  presetHdAction->setIcon(QIcon(resolveIconPath("Studio/compositionmenu_preset_hd.svg")));
  presetHdAction->setToolTip(QStringLiteral("HD 1080p 30fps preset"));
  presetHdAction->setStatusTip(QStringLiteral("Create a Full HD composition at 30 frames per second"));
  preset4kAction = presetMenu->addAction("4K UHD 30fps");
  preset4kAction->setIcon(QIcon(resolveIconPath("Studio/compositionmenu_preset_4k.svg")));
  preset4kAction->setToolTip(QStringLiteral("4K UHD 30fps preset"));
  preset4kAction->setStatusTip(QStringLiteral("Create a 4K UHD composition at 30 frames per second"));
  presetVerticalAction = presetMenu->addAction("Vertical 1080x1920 30fps");
  presetVerticalAction->setIcon(QIcon(resolveIconPath("Studio/compositionmenu_preset_vertical.svg")));
  presetVerticalAction->setToolTip(QStringLiteral("Vertical 1080x1920 30fps preset"));
  presetVerticalAction->setStatusTip(QStringLiteral("Create a vertical composition at 30 frames per second"));

  duplicateAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.composition.duplicate"), QStringLiteral("コンポジションを複製(&D)")));
  duplicateAction->setIcon(QIcon(resolveIconPath("Studio/compositionmenu_duplicate.svg")));
  duplicateAction->setToolTip(QStringLiteral("Duplicate Composition"));
  duplicateAction->setStatusTip(QStringLiteral("Duplicate the current composition"));
  renameAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.composition.rename"), QStringLiteral("名前を変更(&R)...")));
  renameAction->setIcon(QIcon(resolveIconPath("Studio/compositionmenu_rename.svg")));
  renameAction->setToolTip(QStringLiteral("Rename Composition"));
  renameAction->setStatusTip(QStringLiteral("Rename the current composition"));
  deleteAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.composition.delete"), QStringLiteral("コンポジションを削除(&X)...")));
  deleteAction->setIcon(QIcon(resolveIconPath("Studio/compositionmenu_delete.svg")));
  deleteAction->setToolTip(QStringLiteral("Delete Composition"));
  deleteAction->setStatusTip(QStringLiteral("Delete the current composition"));

  settingsAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.composition.settings"), QStringLiteral("設定 (&S)...")), menu);
  settingsAction->setIcon(QIcon(resolveIconPath("Studio/compositionmenu_settings.svg")));
  settingsAction->setToolTip(QStringLiteral("Composition Settings"));
  settingsAction->setStatusTip(QStringLiteral("Open the composition settings dialog"));

  colorAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.composition.background_color"), QStringLiteral("背景色(&B)...")));
  colorAction->setShortcut(ShortcutBindings::instance().shortcut(ShortcutId::CompositionColor));
  colorAction->setIcon(QIcon(resolveIconPath("Studio/compositionmenu_background.svg")));
  colorAction->setToolTip(QStringLiteral("Composition Background Color"));
  colorAction->setStatusTip(QStringLiteral("Change the composition background color"));

  sendAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.composition.send_to_main"), QStringLiteral("メインプロジェクトへ送信(&T)...")), menu);
  sendAction->setIcon(QIcon(resolveIconPath("Studio/compositionmenu_send_project.svg")));
  sendAction->setToolTip(QStringLiteral("Send Composition to Main Project"));
  sendAction->setStatusTip(QStringLiteral("Send the composition to the main project"));
  addToRenderQueueAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.composition.add_to_render_queue"), QStringLiteral("レンダーキューに追加(&Q)")), menu);
  addToRenderQueueAction->setStatusTip(
      QStringLiteral("Queue the full composition range for rendering"));
  addToRenderQueueAction->setIcon(QIcon(resolveIconPath("Studio/rendermenu_add_current.svg")));
  addToRenderQueueAction->setToolTip(QStringLiteral("Add Composition to Render Queue"));
  addToRenderQueueAction->setStatusTip(QStringLiteral("Queue the full composition range for rendering"));
  addCurrentFrameToRenderQueueAction = new QAction(
      TranslationManager::instance().tr(QStringLiteral("menu.composition.add_current_frame"), QStringLiteral("現在フレームをレンダーキューに追加")), menu);
  addCurrentFrameToRenderQueueAction->setStatusTip(
      QStringLiteral("Queue only the active composition frame for rendering"));
  addCurrentFrameToRenderQueueAction->setStatusTip(
      QStringLiteral("Queue only the active frame for rendering"));
  addCurrentFrameToRenderQueueAction->setIcon(
      QIcon(resolveIconPath("Studio/rendermenu_add_current.svg")));
  addCurrentFrameToRenderQueueAction->setToolTip(QStringLiteral("Add Current Frame to Render Queue"));
  addCurrentFrameToRenderQueueAction->setStatusTip(QStringLiteral("Queue only the active frame for rendering"));
  addWorkAreaToRenderQueueAction = new QAction(
      TranslationManager::instance().tr(QStringLiteral("menu.composition.add_work_area"), QStringLiteral("ワークエリアをレンダーキューに追加")), menu);
  addWorkAreaToRenderQueueAction->setStatusTip(
      QStringLiteral("Queue only the current work area for rendering"));
  addWorkAreaToRenderQueueAction->setStatusTip(
      QStringLiteral("Queue the current work area for rendering"));
  addWorkAreaToRenderQueueAction->setIcon(
      QIcon(resolveIconPath("Studio/rendermenu_add_all.svg")));
  addWorkAreaToRenderQueueAction->setToolTip(QStringLiteral("Add Work Area to Render Queue"));
  addWorkAreaToRenderQueueAction->setStatusTip(QStringLiteral("Queue the current work area for rendering"));
  addSelectedLayersToRenderQueueAction = new QAction(
      TranslationManager::instance().tr(QStringLiteral("menu.composition.add_selected_layers"), QStringLiteral("選択レイヤーのみをレンダーキューに追加")), menu);
  addSelectedLayersToRenderQueueAction->setStatusTip(
      QStringLiteral("Queue the selected layers for the full composition range"));
  addSelectedLayersToRenderQueueAction->setStatusTip(
      QStringLiteral("Queue only the currently selected layers"));
  addSelectedLayersToRenderQueueAction->setIcon(
      QIcon(resolveIconPath("Studio/rendermenu_add_current.svg")));
  addSelectedLayersToRenderQueueAction->setToolTip(QStringLiteral("Add Selected Layers to Render Queue"));
  addSelectedLayersToRenderQueueAction->setStatusTip(QStringLiteral("Queue only the currently selected layers"));
  addSelectedCurrentFrameToRenderQueueAction = new QAction(
      TranslationManager::instance().tr(QStringLiteral("menu.composition.render_selected_current_frame"), QStringLiteral("選択レイヤーを現在フレームだけレンダー")), menu);
  addSelectedCurrentFrameToRenderQueueAction->setIcon(
      QIcon(resolveIconPath("Studio/rendermenu_add_current.svg")));
  addSelectedCurrentFrameToRenderQueueAction->setToolTip(QStringLiteral("Render Selected Layers Current Frame"));
  addSelectedCurrentFrameToRenderQueueAction->setStatusTip(QStringLiteral("Render the selected layers for the current frame only"));
  addSelectedWorkAreaToRenderQueueAction = new QAction(
      TranslationManager::instance().tr(QStringLiteral("menu.composition.render_selected_work_area"), QStringLiteral("選択レイヤーをワークエリアだけレンダー")), menu);
  addSelectedWorkAreaToRenderQueueAction->setIcon(
      QIcon(resolveIconPath("Studio/rendermenu_add_all.svg")));
  addSelectedWorkAreaToRenderQueueAction->setToolTip(QStringLiteral("Render Selected Layers Work Area"));
  addSelectedWorkAreaToRenderQueueAction->setStatusTip(QStringLiteral("Render the selected layers for the work area only"));
  advancedRenderQueueAction = new QAction(
      TranslationManager::instance().tr(QStringLiteral("menu.composition.open_advanced_render_settings"), QStringLiteral("高度なレンダー設定を開く…")), menu);
  advancedRenderQueueAction->setStatusTip(
      QStringLiteral("Open the render manager to configure range, layers, region, and output settings"));
  advancedRenderQueueAction->setStatusTip(
      QStringLiteral("Open the render manager for detailed queue settings"));
  advancedRenderQueueAction->setIcon(
      QIcon(resolveIconPath("Studio/rendermenu_settings.svg")));
  advancedRenderQueueAction->setToolTip(QStringLiteral("Open Advanced Render Settings"));
  advancedRenderQueueAction->setStatusTip(QStringLiteral("Open the render manager for detailed queue settings"));

 menu->addAction(createAction);
 menu->addMenu(presetMenu);
 menu->addSeparator();
 menu->addAction(duplicateAction);
 menu->addAction(renameAction);
 menu->addAction(deleteAction);
 menu->addSeparator();
 menu->addAction(settingsAction);
 menu->addAction(sendAction);
 auto* renderQueueAddMenu = menu->addMenu(TranslationManager::instance().tr(QStringLiteral("menu.composition.render_queue_add"), QStringLiteral("レンダーキューに追加")));
 renderQueueAddMenu->setAccessibleName(QStringLiteral("Add to render queue"));
 renderQueueAddMenu->setAccessibleDescription(
     QStringLiteral("Choose composition range and layer scope for a new render queue item."));
 renderQueueAddMenu->addAction(addToRenderQueueAction);
 renderQueueAddMenu->addAction(addCurrentFrameToRenderQueueAction);
 renderQueueAddMenu->addAction(addWorkAreaToRenderQueueAction);
 renderQueueAddMenu->addSeparator();
 renderQueueAddMenu->addAction(addSelectedLayersToRenderQueueAction);
 renderQueueAddMenu->addAction(addSelectedCurrentFrameToRenderQueueAction);
 renderQueueAddMenu->addAction(addSelectedWorkAreaToRenderQueueAction);
 menu->addAction(advancedRenderQueueAction);
 menu->addSeparator();
 menu->addAction(colorAction);

 QObject::connect(createAction, &QAction::triggered, menu, [this]() { showCreate(); });
 QObject::connect(presetHdAction, &QAction::triggered, menu, [this]() { createFromPreset(ArtifactCompositionInitParams::hdPreset()); });
 QObject::connect(preset4kAction, &QAction::triggered, menu, [this]() { createFromPreset(ArtifactCompositionInitParams::fourKPreset()); });
 QObject::connect(presetVerticalAction, &QAction::triggered, menu, [this]() { createFromPreset(ArtifactCompositionInitParams::verticalPreset()); });
 QObject::connect(duplicateAction, &QAction::triggered, menu, [this]() { duplicateCurrent(); });
 QObject::connect(renameAction, &QAction::triggered, menu, [this]() { renameCurrent(); });
 QObject::connect(deleteAction, &QAction::triggered, menu, [this]() { removeCurrent(); });
 QObject::connect(settingsAction, &QAction::triggered, menu, [this]() { showSettings(); });
 QObject::connect(sendAction, &QAction::triggered, menu, [this]() { sendCurrentComposition(); });
 QObject::connect(addToRenderQueueAction, &QAction::triggered, menu,
                  [this]() { addCurrentToRenderQueue(); });
 QObject::connect(addCurrentFrameToRenderQueueAction, &QAction::triggered, menu,
                  [this]() { addCurrentFrameToRenderQueue(); });
 QObject::connect(addWorkAreaToRenderQueueAction, &QAction::triggered, menu,
                  [this]() { addWorkAreaToRenderQueue(); });
 QObject::connect(addSelectedLayersToRenderQueueAction, &QAction::triggered, menu,
                  [this]() { addSelectedLayersToRenderQueue(0); });
 QObject::connect(addSelectedCurrentFrameToRenderQueueAction, &QAction::triggered, menu,
                  [this]() { addSelectedLayersToRenderQueue(4); });
 QObject::connect(addSelectedWorkAreaToRenderQueueAction, &QAction::triggered, menu,
                  [this]() { addSelectedLayersToRenderQueue(1); });
 QObject::connect(advancedRenderQueueAction, &QAction::triggered, menu,
                  [this]() { showAdvancedRenderQueue(); });
 QObject::connect(colorAction, &QAction::triggered, menu, [this]() { showColor(); });
}

void ArtifactCompositionMenu::Impl::showCreate()
{
 auto dialog = new CreateCompositionDialog(mainWindow_);
 if (dialog->exec()) {
  const ArtifactCompositionInitParams params = dialog->acceptedInitParams();
  QTimer::singleShot(0, mainWindow_ ? mainWindow_ : menu_, [params]() {
   if (auto* service = ArtifactProjectService::instance()) {
    service->createComposition(params);
   }
  });
 }
 dialog->deleteLater();
}

void ArtifactCompositionMenu::Impl::createFromPreset(const ArtifactCompositionInitParams& params)
{
 auto* service = ArtifactProjectService::instance();
 if (!service) {
  QMessageBox::warning(mainWindow_ ? mainWindow_ : menu_,
   "Composition",
   TranslationManager::instance().tr(QStringLiteral("dialog.composition.project_service_unavailable"), QStringLiteral("プロジェクトサービスが利用できません。")));
  return;
 }
 service->createComposition(params);
}

void ArtifactCompositionMenu::Impl::duplicateCurrent()
{
 auto* service = ArtifactProjectService::instance();
 auto current = service->currentComposition().lock();
 if (!current) {
  return;
 }

 if (!service->duplicateComposition(current->id())) {
  QMessageBox::warning(mainWindow_ ? mainWindow_ : menu_,
   "Composition",
   TranslationManager::instance().tr(QStringLiteral("dialog.composition.duplicate_failed"), QStringLiteral("コンポジションの複製に失敗しました。")));
 }
}

void ArtifactCompositionMenu::Impl::renameCurrent()
{
 auto* service = ArtifactProjectService::instance();
 auto current = service->currentComposition().lock();
 if (!current) {
  return;
 }

 bool ok = false;
 const QString newName = ArtifactRenameDialog::getName(
  mainWindow_ ? mainWindow_ : menu_,
  ArtifactRenameTarget::Composition,
  current->settings().compositionName().toQString().trimmed(),
  QStringLiteral("Composition Menu / Current Composition"), {}, {}, &ok);
 if (!ok) {
  return;
 }
 const QString trimmed = newName.trimmed();
 if (trimmed.isEmpty()) {
  return;
 }
 if (!service->renameComposition(current->id(), UniString(trimmed))) {
  QMessageBox::warning(mainWindow_ ? mainWindow_ : menu_,
   "Composition",
   TranslationManager::instance().tr(QStringLiteral("dialog.composition.rename_failed"), QStringLiteral("コンポジション名の変更に失敗しました。")));
 }
}

void ArtifactCompositionMenu::Impl::removeCurrent()
{
 auto* service = ArtifactProjectService::instance();
 auto current = service->currentComposition().lock();
 if (!current) {
  return;
 }

 const QString message = service->compositionRemovalConfirmationMessage(current->id());

 if (!ArtifactMessageBox::confirmDelete(mainWindow_ ? mainWindow_ : menu_, TranslationManager::instance().tr(QStringLiteral("dialog.composition.delete_title"), QStringLiteral("コンポジション削除")), message)) {
  return;
 }

 if (!service->removeCompositionWithRenderQueueCleanup(current->id())) {
  QMessageBox::warning(mainWindow_ ? mainWindow_ : menu_,
   "Composition",
  TranslationManager::instance().tr(QStringLiteral("dialog.composition.delete_failed"), QStringLiteral("コンポジションの削除に失敗しました。")));
 }
}









ArtifactCompositionMenu::ArtifactCompositionMenu(QWidget* mainWindow, QWidget* parent)
 : QMenu(parent), impl_(new Impl(this, mainWindow))
{
 setTitle(TranslationManager::instance().tr(QStringLiteral("menu.composition.label"), QStringLiteral("コンポジション(&C)")));
 setIcon(QIcon(resolveIconPath("Studio/menubar_composition.svg")));
 connect(this, &QMenu::aboutToShow, this, &ArtifactCompositionMenu::rebuildMenu);
}

ArtifactCompositionMenu::ArtifactCompositionMenu(QWidget* parent)
 : QMenu(parent), impl_(new Impl(this, nullptr))
{
 setTitle(TranslationManager::instance().tr(QStringLiteral("menu.composition.label"), QStringLiteral("コンポジション(&C)")));
 setIcon(QIcon(resolveIconPath("Studio/menubar_composition.svg")));
 connect(this, &QMenu::aboutToShow, this, &ArtifactCompositionMenu::rebuildMenu);
}

ArtifactCompositionMenu::~ArtifactCompositionMenu()
{
 delete impl_;
}

void ArtifactCompositionMenu::rebuildMenu()
{
 if (!impl_) return;
 auto service = ArtifactProjectService::instance();
 const bool hasComp = service && !service->currentComposition().expired();
 impl_->createAction->setEnabled(service != nullptr);
 if (impl_->presetMenu) {
  impl_->presetMenu->setEnabled(service != nullptr);
 }
 impl_->duplicateAction->setEnabled(hasComp);
 impl_->renameAction->setEnabled(hasComp);
 impl_->deleteAction->setEnabled(hasComp);
 impl_->settingsAction->setEnabled(hasComp);
 impl_->sendAction->setEnabled(hasComp);
 impl_->addToRenderQueueAction->setEnabled(hasComp &&
                                           ArtifactRenderQueueService::instance() != nullptr);
 impl_->addCurrentFrameToRenderQueueAction->setEnabled(
     hasComp && ArtifactRenderQueueService::instance() != nullptr);
 impl_->addWorkAreaToRenderQueueAction->setEnabled(
     hasComp && ArtifactRenderQueueService::instance() != nullptr);
 impl_->addSelectedLayersToRenderQueueAction->setEnabled(
     hasComp && ArtifactRenderQueueService::instance() != nullptr &&
     ArtifactLayerSelectionManager::instance() != nullptr &&
     !ArtifactLayerSelectionManager::instance()->selectedLayersInOrder().isEmpty());
 impl_->addSelectedCurrentFrameToRenderQueueAction->setEnabled(
     impl_->addSelectedLayersToRenderQueueAction->isEnabled());
 impl_->addSelectedWorkAreaToRenderQueueAction->setEnabled(
     impl_->addSelectedLayersToRenderQueueAction->isEnabled());
 impl_->colorAction->setEnabled(hasComp);
}

void ArtifactCompositionMenu::handleCreateCompositionRequested()
{
 if (impl_) impl_->showCreate();
}

}

extern "C++" QMenu*
Artifact::applicationCreateCompositionMenuForWindow(QWidget* mainWindow,
                                                     QWidget* parent)
{
 return new Artifact::ArtifactCompositionMenu(mainWindow, parent);
}
