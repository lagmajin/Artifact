module;

#include <wobjectdefs.h>
#include <QMenu>
#include <QString>
export module Menu.Animation;


export namespace Artifact {

  bool bakeRigidBody2DRange(const QString& compositionId, int firstFrame, int lastFrame);

  class ArtifactAnimationMenu : public QMenu {
   W_OBJECT(ArtifactAnimationMenu)
  private:
   class Impl;
   Impl* impl_;

  public:
   explicit ArtifactAnimationMenu(QWidget* parent = nullptr);
   ~ArtifactAnimationMenu();

   QAction* getAddKeyframeAction() const;
   QAction* getRemoveKeyframeAction() const;
   QAction* getSelectAllKeyframesAction() const;
   QAction* getCopyKeyframesAction() const;
   QAction* getPasteKeyframesAction() const;

  };

} // namespace Artifact
