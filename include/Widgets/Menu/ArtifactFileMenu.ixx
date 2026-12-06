module;
#include <utility>

#include <wobjectdefs.h>
#include <QMenu>
#include <QWidget>
#include <QString>

export module Artifact.Menu.File;


namespace Artifact {
}

export namespace Artifact {

 class ArtifactFileMenu :public QMenu {
  W_OBJECT(ArtifactFileMenu)
 	private:
  //QScopedPointer<ArtifactFileMenuPrivate> pImpl_;
 class Impl;
 Impl* Impl_;
 public:
  explicit ArtifactFileMenu(QWidget* parent = nullptr);
  ~ArtifactFileMenu();

  void resetRecentFilesMenu();
  /*signals:*/
 public:
  void rebuildMenu();
  W_SLOT(rebuildMenu, ());
 protected:
 public:
  void projectCreateRequested();
  void projectClosed();
  void restartApplication();
  void quitApplication();
  W_SLOT(projectCreateRequested, ());
  W_SLOT(projectClosed, ());
  W_SLOT(restartApplication, ());
  W_SLOT(quitApplication, ());
 };

void importOtioTimelineFile(QWidget* parent);
void exportCurrentCompositionOtioFile(QWidget* parent);













};
