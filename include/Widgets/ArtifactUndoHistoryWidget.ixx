module;
#include <QWidget>
#include <QListWidget>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <wobjectdefs.h>
export module Artifact.Widgets.UndoHistoryWidget;



import Undo.UndoManager;

export namespace Artifact {

class ArtifactUndoHistoryWidget : public QWidget {
 W_OBJECT(ArtifactUndoHistoryWidget)
public:
 explicit ArtifactUndoHistoryWidget(QWidget* parent = nullptr);
 ~ArtifactUndoHistoryWidget() override;

 void refreshHistory();

private:
 class Impl;
 Impl* impl_;
};

}
