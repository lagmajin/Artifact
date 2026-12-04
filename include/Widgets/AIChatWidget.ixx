module;
#include <wobjectdefs.h>
#include <QWidget>
export module Widgets.AIChatWidget;





import Utils.String.UniString;

export namespace Artifact {
using ArtifactCore::UniString;

class AIChatWidget : public QWidget {
 W_OBJECT(AIChatWidget)
private:
    class Impl;
    Impl* impl_;
public:
    AIChatWidget(QWidget* parent = nullptr);
    ~AIChatWidget();

    void sendUserMessage(const UniString& msg);

    void setProvider(const UniString& provider);
};

}
