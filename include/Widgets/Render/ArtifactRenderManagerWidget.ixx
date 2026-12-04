module;

//#include "WickedEngine.h"

#include <memory>

#include <wobjectdefs.h>
#include <QWidget>

export module ArtifactRenderManagerWidget;





namespace Artifact {

class RendererQueueModel
{
	
};


 class ArtifactRenderManagerWidgetPrivate;

 //class wi::Application;

   export class ArtifactRenderManagerWidget :public QWidget{
	//Q_OBJECT
   private:
	//std::unique_ptr<ArtifactRenderManagerWidgetPrivate> pImpl_;
	bool initialized = false;
	//wi::Application* app=nullptr;
   protected:
	bool event(QEvent* e) override;
   public:
	explicit ArtifactRenderManagerWidget(QWidget* parent = nullptr);
	~ArtifactRenderManagerWidget();
	void clear();
   };

 }  // namespace Artifact
