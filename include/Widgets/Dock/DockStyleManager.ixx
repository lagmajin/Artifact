module;
#include <wobjectdefs.h>
#include <QObject>
#include <QColor>
#include <QEvent>
#include <QWidget>

export module Widgets.Dock.StyleManager;




export namespace Artifact {

class DockStyleManager : public QObject {
    W_OBJECT(DockStyleManager)
private:
    class Impl;
    Impl* impl_;

    void scheduleRefresh();
    void refreshDockDecorations();
    
public:
    // QADS types remain an implementation detail of the current adapter.
    explicit DockStyleManager(QWidget* dockSurface, QObject* parent = nullptr);
    ~DockStyleManager();
    
    void setGlowEnabled(bool enabled);
    void setGlowColor(const QColor& color);
    void setGlowWidth(int width);
    void setGlowIntensity(float intensity);
    void applyStyle();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
};

}
