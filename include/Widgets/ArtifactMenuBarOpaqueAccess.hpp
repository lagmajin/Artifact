#pragma once

class QWidget;
class QMenu;

namespace Artifact {

QWidget* applicationCreateMenuBarForWindow(QWidget* owner);
void applicationDestroyMenuBarForWindow(QWidget* menuBar);
void applicationRefreshMenuBarForWindow(QWidget* menuBar);
void* applicationSubscribeMenuBarTimelineCommandsForWindow(QWidget** mainWindow);
void applicationDestroyMenuBarTimelineCommandSubscriptionForWindow(
    void* subscriptions);
void* applicationSubscribeMenuBarTimeRemapCommandForWindow();
void applicationDestroyMenuBarTimeRemapCommandSubscriptionForWindow(
    void* subscriptions);
void applicationPopulateDockPanelMenuForWindow(QWidget* mainWindow,
                                               QMenu* menu);

QMenu* applicationCreateFileMenuForWindow(QWidget* parent);
QMenu* applicationCreateEditMenuForWindow(QWidget* mainWindow,
                                          QWidget* parent);
QMenu* applicationCreateCompositionMenuForWindow(QWidget* mainWindow,
                                                 QWidget* parent);
QMenu* applicationCreateLayerMenuForWindow(QWidget* mainWindow,
                                           QWidget* parent);
QMenu* applicationCreateEffectMenuForWindow(QWidget* parent);
QMenu* applicationCreateAnimationMenuForWindow(QWidget* parent);
QMenu* applicationCreateScriptMenuForWindow(QWidget* parent);
QMenu* applicationCreateRenderMenuForWindow(QWidget* mainWindow,
                                            QWidget* parent);
QMenu* applicationCreateTimeMenuForWindow(QWidget* parent);
QMenu* applicationCreateViewMenuForWindow(QWidget* mainWindow, QWidget* parent);
QMenu* applicationCreateOptionMenuForWindow(QWidget* parent);
QMenu* applicationCreateTestMenuForWindow(QWidget* parent);
QMenu* applicationCreateHelpMenuForWindow(QWidget* parent);

} // namespace Artifact
