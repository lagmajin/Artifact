module;
#include <utility>
#include <QMenu>
#include <QAction>
#include <QMessageBox>
#include <QApplication>
#include <QDialog>
#include <QRect>
#include <QStringList>
#include <QDockWidget>
#include <QWidget>
#include <QMetaObject>
#include <QPointer>
#include <wobjectimpl.h>
#include <vector>

#include "../../../include/Widgets/ArtifactMenuBarOpaqueAccess.hpp"
module Menu.Render;
import Translation.Manager;

import Event.Bus;
import Artifact.Event.Effects.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Event.Project.Composition.Types;
import Artifact.Widgets.RenderCenterWindow;
import Artifact.Widget.Dialog.RenderOutputSetting;
import Utils.Path;
import Artifact.Widgets.Test.ScrollPoC;
import UI.ShortcutBindings;

namespace Artifact {
using namespace ArtifactCore;

struct RenderMenuQueueSnapshot {
 bool hasQueueService = false;
 bool hasJobs = false;
};
struct RenderMenuCompositionSnapshot {
 bool hasComposition = false;
 double frameRate = 0.0;
 QString compositionId;
 QString compositionName;
};
struct RenderMenuPreflightSnapshot {
 QString summary;
 QStringList details;
};
RenderMenuQueueSnapshot renderMenuQueueSnapshot();
RenderMenuCompositionSnapshot renderMenuCompositionSnapshot();
RenderMenuPreflightSnapshot renderMenuPreflightSnapshot();
bool addRenderMenuCompositionToQueue(const QString& compositionId,
                                    const QString& compositionName);
int addAllCompositionsToRenderQueue();
void startAllRenderJobs();
void pauseAllRenderJobs();
void cancelAllRenderJobs();
void clearAllRenderQueues();

namespace {
QDockWidget* findDockByTitle(QWidget* window, const QString& title)
{
 if (!window) return nullptr;
 const auto docks = window->findChildren<QDockWidget*>();
 for (QDockWidget* dock : docks) {
  if (dock && dock->windowTitle() == title) return dock;
 }
 return nullptr;
}

void setDockVisible(QWidget* window, const QString& title, bool visible)
{
 auto* dock = findDockByTitle(window, title);
 if (!dock) return;
 dock->setVisible(visible);
 if (visible) dock->raise();
}

void activateDock(QWidget* window, const QString& title)
{
 auto* dock = findDockByTitle(window, title);
 if (!dock) return;
 dock->setVisible(true);
 dock->raise();
 dock->activateWindow();
}

void addFloatingDock(QWidget* window, const QString& title,
                     const QString& dockId, QWidget* widget,
                     const QRect& floatingGeometry)
{
 if (!window || !widget) return;
 auto* dock = new QDockWidget(title, window);
 dock->setObjectName(dockId);
 dock->setWidget(widget);
 dock->setFloating(true);
 dock->setGeometry(floatingGeometry);
 dock->show();
}

 QWidget* findWidgetByClassHint(const QString& classHint)
 {
  const auto widgets = QApplication::allWidgets();
  for (QWidget* w : widgets) {
   if (!w) continue;
   const QString className = QString::fromLatin1(w->metaObject()->className());
   if (className.contains(classHint, Qt::CaseInsensitive)) {
    return w;
   }
  }
  return nullptr;
 }
}

W_OBJECT_IMPL(ArtifactRenderMenu)

class ArtifactRenderMenu::Impl {
public:
 Impl(ArtifactRenderMenu* menu, QWidget* mainWindow);
 ~Impl() = default;

 ArtifactRenderMenu* menu_ = nullptr;
 QWidget* mainWindow_ = nullptr;
 QAction* addCurrentToQueueAction = nullptr;
 QAction* addAllCompositionsAction = nullptr;
 QAction* showQueueAction = nullptr;
 QAction* showRenderManagerAction = nullptr;
 QAction* renderSettingsAction = nullptr;
 QAction* startRenderAction = nullptr;
 QAction* pauseRenderAction = nullptr;
 QAction* cancelRenderAction = nullptr;
 QAction* clearAllAction = nullptr;
 QAction* scrollPoCAction = nullptr;
 std::vector<ArtifactCore::EventBus::Subscription> eventBusSubscriptions_;

 void addCurrentToQueue();
 void addAllCompositions();
 void showQueue();
 void showRenderManager();
 void showRenderSettings();
 void startRender();
 void pauseRender();
 void cancelRender();
 void clearAll();
 void showScrollPoC();
};

ArtifactRenderMenu::Impl::Impl(ArtifactRenderMenu* menu, QWidget* mainWindow)
 : menu_(menu), mainWindow_(mainWindow)
{
 addCurrentToQueueAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.render.add_to_queue"), QStringLiteral("現在のコンポジションをレンダーキューに追加(&A)")));
 addCurrentToQueueAction->setStatusTip(
     QStringLiteral("Add the active composition to the render queue"));
 addCurrentToQueueAction->setStatusTip(
     QStringLiteral("Add the active composition to the render queue"));
 addCurrentToQueueAction->setShortcut(
     ShortcutBindings::instance().shortcut(ShortcutId::RenderAddCurrentToQueue));
 addCurrentToQueueAction->setIcon(QIcon(resolveIconPath("Studio/rendermenu_add_current.svg")));
 addCurrentToQueueAction->setToolTip(QStringLiteral("Add Composition to Render Queue"));
 addCurrentToQueueAction->setStatusTip(QStringLiteral("Add the active composition to the render queue"));

showQueueAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.render.show_queue"), QStringLiteral("レンダーキューを表示(&Q)...")));
 showQueueAction->setStatusTip(
     QStringLiteral("Open the render queue window"));
 showQueueAction->setStatusTip(QStringLiteral("Open the render queue window"));
 showQueueAction->setShortcut(
     ShortcutBindings::instance().shortcut(ShortcutId::RenderShowQueue));
 showQueueAction->setIcon(QIcon(resolveIconPath("Studio/rendermenu_queue.svg")));
 showQueueAction->setToolTip(QStringLiteral("Show Render Queue"));
 showQueueAction->setStatusTip(QStringLiteral("Open the render queue window"));

showRenderManagerAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.render.show_manager"), QStringLiteral("レンダーマネージャーを表示(&M)...")));
 showRenderManagerAction->setStatusTip(
     QStringLiteral("Open the render queue manager"));
 showRenderManagerAction->setStatusTip(
     QStringLiteral("Open the render queue manager"));
 showRenderManagerAction->setShortcut(
     ShortcutBindings::instance().shortcut(ShortcutId::RenderShowManager));
 showRenderManagerAction->setIcon(QIcon(resolveIconPath("Studio/rendermenu_manager.svg")));
 showRenderManagerAction->setToolTip(QStringLiteral("Show Render Manager"));
 showRenderManagerAction->setStatusTip(QStringLiteral("Open the render queue manager"));

renderSettingsAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.render.output_settings"), QStringLiteral("レンダー出力設定(&S)...")));
 renderSettingsAction->setStatusTip(
     QStringLiteral("Configure render output and preflight settings"));
 renderSettingsAction->setStatusTip(
     QStringLiteral("Configure render output and preflight settings"));
 renderSettingsAction->setShortcut(
     ShortcutBindings::instance().shortcut(ShortcutId::RenderSettings));
 renderSettingsAction->setIcon(QIcon(resolveIconPath("Studio/rendermenu_settings.svg")));
 renderSettingsAction->setToolTip(QStringLiteral("Render Output Settings"));
 renderSettingsAction->setStatusTip(QStringLiteral("Configure render output and preflight settings"));

 startRenderAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.render.start"), QStringLiteral("レンダリングを開始／再開(&S)")));
 startRenderAction->setStatusTip(
     QStringLiteral("Start all pending render queue jobs"));
 startRenderAction->setShortcut(
     ShortcutBindings::instance().shortcut(ShortcutId::RenderStart));
 startRenderAction->setIcon(QIcon(resolveIconPath("Studio/rendermenu_start.svg")));
 startRenderAction->setToolTip(QStringLiteral("Start Rendering"));
 startRenderAction->setStatusTip(QStringLiteral("Start all pending render queue jobs"));
 pauseRenderAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.render.pause"), QStringLiteral("レンダリングを一時停止")));
 pauseRenderAction->setStatusTip(
     QStringLiteral("Pause all active render queue jobs"));
 pauseRenderAction->setIcon(QIcon(resolveIconPath("Studio/timemenu_stop.svg")));
 pauseRenderAction->setToolTip(QStringLiteral("Pause Rendering"));
 pauseRenderAction->setStatusTip(QStringLiteral("Pause all active render queue jobs"));
 cancelRenderAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.render.cancel_all"), QStringLiteral("全ジョブをキャンセル")));
 cancelRenderAction->setStatusTip(
     QStringLiteral("Cancel all active render queue jobs"));
 cancelRenderAction->setIcon(QIcon(resolveIconPath("Studio/rendermenu_clear_all.svg")));
 cancelRenderAction->setToolTip(QStringLiteral("Cancel All Render Jobs"));
 cancelRenderAction->setStatusTip(QStringLiteral("Cancel all active render queue jobs"));

 clearAllAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.render.clear_all"), QStringLiteral("すべてのジョブをクリア(&C)")));
 clearAllAction->setStatusTip(QStringLiteral("Remove all render queue jobs"));
 clearAllAction->setIcon(QIcon(resolveIconPath("Studio/rendermenu_clear_all.svg")));
 clearAllAction->setToolTip(QStringLiteral("Clear All Render Jobs"));
 clearAllAction->setStatusTip(QStringLiteral("Remove all render queue jobs"));

 scrollPoCAction = new QAction("Scroll PoC (Floating)", menu);
 scrollPoCAction->setIcon(QIcon(resolveIconPath("Studio/rendermenu_scroll_poc.svg")));
 scrollPoCAction->setToolTip(QStringLiteral("Scroll Proof of Concept"));
 scrollPoCAction->setStatusTip(QStringLiteral("Open the floating scroll test panel"));

 menu->addAction(addCurrentToQueueAction);
  addAllCompositionsAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.render.add_all_compositions"), QStringLiteral("全コンポジションをキューに追加(&A)")), menu);
  addAllCompositionsAction->setStatusTip(
      QStringLiteral("Add every composition to the render queue"));
  addAllCompositionsAction->setIcon(QIcon(resolveIconPath("Studio/rendermenu_add_all.svg")));
  addAllCompositionsAction->setToolTip(QStringLiteral("Add All Compositions to Render Queue"));
  addAllCompositionsAction->setStatusTip(QStringLiteral("Add every composition to the render queue"));
 menu->addAction(addAllCompositionsAction);
 menu->addSeparator();
 menu->addAction(showQueueAction);
 menu->addAction(showRenderManagerAction);
 menu->addAction(renderSettingsAction);
 menu->addSeparator();
 menu->addAction(startRenderAction);
 menu->addAction(pauseRenderAction);
 menu->addAction(cancelRenderAction);
 menu->addAction(clearAllAction);
 menu->addSeparator();
 menu->addAction(scrollPoCAction);

 QObject::connect(addCurrentToQueueAction, &QAction::triggered, menu, [this]() { addCurrentToQueue(); });
 QObject::connect(addAllCompositionsAction, &QAction::triggered, menu, [this]() { addAllCompositions(); });
 QObject::connect(showQueueAction, &QAction::triggered, menu, [this]() { showQueue(); });
 QObject::connect(showRenderManagerAction, &QAction::triggered, menu, [this]() { showRenderManager(); });
 QObject::connect(renderSettingsAction, &QAction::triggered, menu, [this]() { showRenderSettings(); });
 QObject::connect(startRenderAction, &QAction::triggered, menu, [this]() { startRender(); });
 QObject::connect(pauseRenderAction, &QAction::triggered, menu, [this]() { pauseRender(); });
 QObject::connect(cancelRenderAction, &QAction::triggered, menu, [this]() { cancelRender(); });
 QObject::connect(clearAllAction, &QAction::triggered, menu, [this]() { clearAll(); });
 QObject::connect(scrollPoCAction, &QAction::triggered, menu, [this]() { showScrollPoC(); });

 auto& eventBus = ArtifactCore::globalEventBus();
 auto refreshOnGuiThread = [this](auto const&) {
   const QPointer<ArtifactRenderMenu> guard(menu_);
   QMetaObject::invokeMethod(
       menu_, [guard]() {
         if (guard) {
           guard->rebuildMenu();
         }
       }, Qt::QueuedConnection);
 };
 eventBusSubscriptions_.push_back(eventBus.subscribe<ProjectChangedEvent>(
      refreshOnGuiThread));
 eventBusSubscriptions_.push_back(eventBus.subscribe<CompositionCreatedEvent>(
      refreshOnGuiThread));
 eventBusSubscriptions_.push_back(eventBus.subscribe<CurrentCompositionChangedEvent>(
      refreshOnGuiThread));
 eventBusSubscriptions_.push_back(eventBus.subscribe<RenderQueueChangedEvent>(
      refreshOnGuiThread));
}

void ArtifactRenderMenu::Impl::showScrollPoC()
{
 if (auto* mw = qobject_cast<QWidget*>(mainWindow_)) {
  auto* poc = new ArtifactScrollPoCWidget();
  addFloatingDock(mw, QStringLiteral("Scroll PoC"),
                  QStringLiteral("scroll_poc_dock"), poc,
                  QRect(100, 100, 600, 400));
 }
}

void ArtifactRenderMenu::Impl::addCurrentToQueue()
{
 const auto composition = renderMenuCompositionSnapshot();
 if (!composition.hasComposition || !addRenderMenuCompositionToQueue(
         composition.compositionId, composition.compositionName)) {
  QMessageBox::information(mainWindow_ ? mainWindow_ : menu_, "Render", TranslationManager::instance().tr(QStringLiteral("dialog.render.no_active_composition"), QStringLiteral("アクティブなコンポジションがありません。")));
  return;
 }
 
 showQueue();
}

void ArtifactRenderMenu::Impl::addAllCompositions()
{
 const int added = addAllCompositionsToRenderQueue();
 if (added < 0) return;
 if (added > 0) {
  QMessageBox::information(mainWindow_ ? mainWindow_ : menu_, "Render",
   TranslationManager::instance().tr(QStringLiteral("dialog.render.added_to_queue"), QStringLiteral("%1 個のコンポジションをキューに追加しました。")).arg(added));
 } else {
  QMessageBox::information(mainWindow_ ? mainWindow_ : menu_, "Render",
   TranslationManager::instance().tr(QStringLiteral("dialog.render.no_composition_to_add"), QStringLiteral("追加できるコンポジションがありません。")));
 }

 showQueue();
}

void ArtifactRenderMenu::Impl::showQueue()
{
 // まず既存の独立ウィンドウを探す
 if (auto* window = qobject_cast<ArtifactRenderCenterWindow*>(findWidgetByClassHint("ArtifactRenderCenterWindow"))) {
  window->present();
  return;
 }

 // なければ新しく作成（MainWindowを親にするが、Windowフラグで独立させる）
 auto* newWindow = new ArtifactRenderCenterWindow(mainWindow_);
 newWindow->setAttribute(Qt::WA_DeleteOnClose);
 newWindow->present();
}

void ArtifactRenderMenu::Impl::showRenderManager()
{
 showQueue();
}

void ArtifactRenderMenu::Impl::showRenderSettings()
{
 ArtifactRenderOutputSettingDialog dialog(mainWindow_ ? mainWindow_ : menu_);
 dialog.setWindowTitle(QStringLiteral("Render Output Settings"));
 const auto composition = renderMenuCompositionSnapshot();
 if (composition.hasComposition) {
  dialog.setCompositionFrameRate(composition.frameRate);
  dialog.setFrameRate(composition.frameRate);
 }
 const auto queue = renderMenuQueueSnapshot();
 if (queue.hasQueueService) {
  const auto preflight = renderMenuPreflightSnapshot();
  dialog.setPreflightSummary(preflight.summary);
  dialog.setPreflightDetails(preflight.details);
 }
 dialog.exec();
}

void ArtifactRenderMenu::Impl::startRender()
{
 startAllRenderJobs();
}

void ArtifactRenderMenu::Impl::pauseRender()
{
 pauseAllRenderJobs();
}

void ArtifactRenderMenu::Impl::cancelRender()
{
 cancelAllRenderJobs();
}

void ArtifactRenderMenu::Impl::clearAll()
{
 clearAllRenderQueues();
}

ArtifactRenderMenu::ArtifactRenderMenu(QWidget* mainWindow, QWidget* parent)
 : QMenu(parent), impl_(new Impl(this, mainWindow))
{
 setTitle(TranslationManager::instance().tr(QStringLiteral("menu.render.label"), QStringLiteral("レンダー(&R)")));
 setIcon(QIcon(resolveIconPath("Studio/menubar_render.svg")));
 connect(this, &QMenu::aboutToShow, this, &ArtifactRenderMenu::rebuildMenu);
}

ArtifactRenderMenu::~ArtifactRenderMenu()
{
 delete impl_;
}

void ArtifactRenderMenu::rebuildMenu()
{
 if (!impl_) return;
 const auto composition = renderMenuCompositionSnapshot();
 const auto queue = renderMenuQueueSnapshot();
 impl_->addCurrentToQueueAction->setEnabled(composition.hasComposition);
 if (impl_->addAllCompositionsAction) {
  impl_->addAllCompositionsAction->setEnabled(queue.hasQueueService);
 }
 if (impl_->showQueueAction) {
  impl_->showQueueAction->setEnabled(true);
 }
 if (impl_->showRenderManagerAction) {
  impl_->showRenderManagerAction->setEnabled(true);
 }
 if (impl_->renderSettingsAction) {
  impl_->renderSettingsAction->setEnabled(true);
 }
 
 impl_->startRenderAction->setEnabled(queue.hasJobs);
 impl_->pauseRenderAction->setEnabled(queue.hasJobs);
 impl_->cancelRenderAction->setEnabled(queue.hasJobs);
 impl_->clearAllAction->setEnabled(queue.hasJobs);
 if (impl_->scrollPoCAction) {
  impl_->scrollPoCAction->setEnabled(static_cast<bool>(impl_->mainWindow_));
 }
}

}

extern "C++" QMenu*
Artifact::applicationCreateRenderMenuForWindow(QWidget* mainWindow, QWidget* parent)
{
 return new Artifact::ArtifactRenderMenu(mainWindow, parent);
}
