#pragma once

#include <QToolBar>

namespace Artifact {

QToolBar* applicationCreateToolBarForWindow(QWidget* parent);
void applicationToolBarSetOptionsBarForWindow(QToolBar* toolBar,
                                               QWidget* toolOptionsBar);
void applicationToolBarRefreshApplicationStateForWindow(QToolBar* toolBar);
void applicationToolBarRefreshSettingsForWindow(QToolBar* toolBar);
void applicationToolBarSetWorkspaceModeForWindow(QToolBar* toolBar, int mode);
int applicationToolBarWorkspaceModeForWindow(QToolBar* toolBar);

} // namespace Artifact
