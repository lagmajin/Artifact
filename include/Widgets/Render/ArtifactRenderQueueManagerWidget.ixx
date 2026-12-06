module;
#include <wobjectdefs.h>
#include <QString>
#include <QStringList>
#include <QWidget>
export module Artifact.Widgets.Render.QueueManager;

namespace Artifact::RenderQueueManagerSupport {

bool hasActiveComposition();
QStringList selectedLayerIdsInOrder();
int addAllCompositions(const QString& outputDirectory);
bool batchRendererAvailable();
bool hasBatchTemplates();

struct BatchTemplateAddResult {
  int jobCount = 0;
  QString templateName;
  bool usedNamedTemplate = false;
  bool rendererAvailable = false;
};

BatchTemplateAddResult addUsingBatchTemplate(const QString& outputDirectory);

} // namespace Artifact::RenderQueueManagerSupport




export namespace Artifact
{

	
	




 class RenderQueueManagerWidget :public QWidget {
  W_OBJECT(RenderQueueManagerWidget)
 private:
  class Impl;
  Impl* impl_;
 protected:
 	
 public:
  explicit RenderQueueManagerWidget(QWidget* parent = nullptr);
  ~RenderQueueManagerWidget();
  QSize sizeHint() const override;
  void setFloatingMode(bool isFloating);
 protected:
  void showEvent(QShowEvent* event) override;
 };








};
