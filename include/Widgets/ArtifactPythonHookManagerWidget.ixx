module;

#include <QWidget>
#include <wobjectdefs.h>
export module Artifact.Widgets.PythonHookManagerWidget;


export namespace Artifact {

class ArtifactPythonHookManagerWidget : public QWidget {
 W_OBJECT(ArtifactPythonHookManagerWidget)
public:
 explicit ArtifactPythonHookManagerWidget(QWidget* parent = nullptr);
 ~ArtifactPythonHookManagerWidget() override;

 void refresh();

private:
 class Impl;
 Impl* impl_;
};

}
