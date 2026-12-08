module;
#include "../../include/Widgets/ArtifactMenuBarOpaqueAccess.hpp"
#include <vector>
#include <QAction>
#include <QFont>
#include <QFontMetrics>
#include <QIcon>
#include <QSize>
#include <QSizePolicy>
#include <QMenuBar>
#include <QMenu>
#include <QWidget>
#include <QToolButton>
#include <wobjectimpl.h>
module Menu.MenuBar;


import Application.AppSettings;
import Settings.Accessibility;

namespace Artifact {

extern "C++" QWidget* applicationCreateMenuBarForWindow(QWidget* owner) {
  auto* menuBar = new ArtifactMenuBar(owner, owner);
  return menuBar;
}

extern "C++" void applicationDestroyMenuBarForWindow(QWidget* menuBar) {
  delete static_cast<ArtifactMenuBar*>(menuBar);
}

extern "C++" void applicationRefreshMenuBarForWindow(QWidget* menuBar) {
  if (auto* artifactMenuBar = static_cast<ArtifactMenuBar*>(menuBar)) {
    artifactMenuBar->refreshFontFromSettings();
  }
}

namespace {
constexpr qreal kMenuBarVisualScale = 1.2;

QFont scaledMenuFont(const QFont& baseFont)
{
 const auto* settings = ArtifactCore::ArtifactAppSettings::instance();
 const int scalePercent = settings ? settings->menuBarFontScalePercent() : 132;
 const qreal factor = qBound(0.5, static_cast<qreal>(scalePercent) / 100.0, 2.0) *
                      kMenuBarVisualScale;
 QFont font = baseFont;
 const qreal pointSize = font.pointSizeF() > 0 ? font.pointSizeF() : 10.0;
 font.setPointSizeF(pointSize * factor);
 return font;
}

void setTopLevelMenuMnemonic(QMenu* menu, const QString& title)
{
 if (menu) {
  // Translation labels may omit the Japanese menu's access key.  Keep the
  // visible VS-style parenthesized key and let QMenu provide its native Alt
  // navigation, rather than introducing a second shortcut dispatch path.
  menu->setTitle(title);
 }
}

int requiredMenuBarWidth(const QMenuBar* menuBar, const QFont& font)
{
 if (!menuBar) {
  return 0;
 }

 const QFontMetrics fm(font);
 const int visualIconSize = 19;
 int width = 0;
 for (const QAction* action : menuBar->actions()) {
  if (!action || !action->isVisible()) {
   continue;
  }
  const int iconWidth = action->icon().isNull() ? 0 : visualIconSize;
  const int spacing = action->icon().isNull() ? 0 : 5;
  width += fm.horizontalAdvance(action->text()) + iconWidth + spacing + 9;
 }
 return width + 8;
}


}

W_OBJECT_IMPL(ArtifactMenuBar)

class ArtifactMenuBar::Impl {
public:
 Impl(QWidget* mainWindow, ArtifactMenuBar* menuBar);
 ~Impl() {
  applicationDestroyMenuBarTimelineCommandSubscriptionForWindow(
      timelineCommandSubscriptions_);
  applicationDestroyMenuBarTimeRemapCommandSubscriptionForWindow(
      timeRemapCommandSubscriptions_);
 }

 QWidget* mainWindow_ = nullptr;
 ArtifactMenuBar* menuBar_ = nullptr;
 QFont baseFont_;

 QMenu* fileMenu = nullptr;
 QMenu* editMenu = nullptr;
 QMenu* compMenu = nullptr;
 QMenu* layerMenu = nullptr;
 QMenu* effectMenu = nullptr;
 QMenu* animationMenu = nullptr;
 QMenu* scriptMenu = nullptr;
 QMenu* renderMenu = nullptr;
 QMenu* timeMenu = nullptr;
 QMenu* viewMenu = nullptr;
 QMenu* optionMenu = nullptr;
 QMenu* testMenu = nullptr;
 QMenu* helpMenu = nullptr;
 void* timelineCommandSubscriptions_ = nullptr;
 void* timeRemapCommandSubscriptions_ = nullptr;
};

ArtifactMenuBar::Impl::Impl(QWidget* mainWindow, ArtifactMenuBar* menuBar)
 : mainWindow_(mainWindow), menuBar_(menuBar)
{
 fileMenu = applicationCreateFileMenuForWindow(menuBar);
 editMenu = applicationCreateEditMenuForWindow(mainWindow, menuBar);
 compMenu = applicationCreateCompositionMenuForWindow(mainWindow, menuBar);
 layerMenu = applicationCreateLayerMenuForWindow(mainWindow, menuBar);
 effectMenu = applicationCreateEffectMenuForWindow(menuBar);
 animationMenu = applicationCreateAnimationMenuForWindow(menuBar);
 scriptMenu = applicationCreateScriptMenuForWindow(menuBar);
 renderMenu = applicationCreateRenderMenuForWindow(mainWindow, menuBar);
 timeMenu = applicationCreateTimeMenuForWindow(menuBar);
 viewMenu = applicationCreateViewMenuForWindow(mainWindow, menuBar);
 optionMenu = applicationCreateOptionMenuForWindow(menuBar);
#if defined(_DEBUG) || !defined(NDEBUG)
 testMenu = applicationCreateTestMenuForWindow(menuBar);
#endif
 helpMenu = applicationCreateHelpMenuForWindow(menuBar);

 // Match the conventional desktop menu bar grammar: top-level menus expose
 // their Alt access keys even when translated labels do not carry mnemonics.
 setTopLevelMenuMnemonic(fileMenu, QStringLiteral("ファイル(&F)"));
 setTopLevelMenuMnemonic(editMenu, QStringLiteral("編集(&E)"));
 setTopLevelMenuMnemonic(compMenu, QStringLiteral("コンポジション(&C)"));
 setTopLevelMenuMnemonic(layerMenu, QStringLiteral("レイヤー(&L)"));
 setTopLevelMenuMnemonic(effectMenu, QStringLiteral("エフェクト(&X)"));
 setTopLevelMenuMnemonic(animationMenu, QStringLiteral("アニメーション(&A)"));
 setTopLevelMenuMnemonic(scriptMenu, QStringLiteral("スクリプト(&S)"));
 setTopLevelMenuMnemonic(renderMenu, QStringLiteral("レンダー(&R)"));
 setTopLevelMenuMnemonic(timeMenu, QStringLiteral("時間(&T)"));
 setTopLevelMenuMnemonic(viewMenu, QStringLiteral("表示(&V)"));
 setTopLevelMenuMnemonic(optionMenu, QStringLiteral("オプション(&O)"));
 if (testMenu) {
  setTopLevelMenuMnemonic(testMenu, QStringLiteral("テスト(&B)"));
 }
 setTopLevelMenuMnemonic(helpMenu, QStringLiteral("ヘルプ(&H)"));

 menuBar->addMenu(fileMenu);
 menuBar->addMenu(editMenu);
 menuBar->addMenu(compMenu);
 menuBar->addMenu(layerMenu);
 menuBar->addMenu(effectMenu);
 menuBar->addMenu(animationMenu);
 menuBar->addMenu(scriptMenu);
 menuBar->addMenu(renderMenu);
 menuBar->addMenu(timeMenu);
 menuBar->addMenu(viewMenu);
 menuBar->addMenu(optionMenu);
#if defined(_DEBUG) || !defined(NDEBUG)
 if (testMenu) {
  menuBar->addMenu(testMenu);
 }
#endif
 menuBar->addMenu(helpMenu);

 auto *addPanelButton = new QToolButton(menuBar);
 addPanelButton->setText(QStringLiteral("+"));
 addPanelButton->setToolTip(QStringLiteral("Add or restore a dock panel"));
 addPanelButton->setAccessibleName(QStringLiteral("Add or restore dock panel"));
 addPanelButton->setAccessibleDescription(
     QStringLiteral("Show and activate a registered dock panel"));
 addPanelButton->setAutoRaise(true);
 addPanelButton->setPopupMode(QToolButton::InstantPopup);
 auto *addPanelMenu = new QMenu(addPanelButton);
 addPanelButton->setMenu(addPanelMenu);
 QObject::connect(addPanelMenu, &QMenu::aboutToShow, menuBar,
                  [mainWindow, addPanelMenu]() {
                    Artifact::applicationPopulateDockPanelMenuForWindow(
                        mainWindow, addPanelMenu);
                  });
 menuBar->setCornerWidget(addPanelButton, Qt::TopRightCorner);

 // Top-level menu titles stay text-only. Icons are reserved for commands
 // inside each menu, where they improve scanning without crowding the bar.
 for (QAction* action : menuBar->actions()) {
  if (action && action->menu()) {
   action->setIcon(QIcon());
  }
 }

 // left-handed: align menus to the right side
 if (Accessibility::isLeftHanded()) {
  menuBar->setLayoutDirection(Qt::RightToLeft);
 }

 // font scale
 const float fs = Accessibility::fontScale();
 if (qAbs(fs - 1.0f) > 0.01f) {
  QFont menuFont = menuBar->font();
  menuFont.setPointSizeF(menuFont.pointSizeF() * fs);
  menuBar->setFont(menuFont);
 }

 timelineCommandSubscriptions_ =
     applicationSubscribeMenuBarTimelineCommandsForWindow(&mainWindow_);
 timeRemapCommandSubscriptions_ =
     applicationSubscribeMenuBarTimeRemapCommandForWindow();
}

ArtifactMenuBar::ArtifactMenuBar(QWidget* mainWindow, QWidget* parent)
 : QMenuBar(parent), impl_(new Impl(mainWindow, this))
{
 setAutoFillBackground(true);
 setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
 impl_->baseFont_ = font();
 refreshFontFromSettings();
}

ArtifactMenuBar::~ArtifactMenuBar()
{
 delete impl_;
}

void ArtifactMenuBar::setMainWindow(QWidget* window)
{
 if (!impl_) return;
 impl_->mainWindow_ = window;
}

void ArtifactMenuBar::refreshFontFromSettings()
{
 if (!impl_) return;
 const QFont f = scaledMenuFont(impl_->baseFont_);
 setFont(f);
 setMinimumWidth(requiredMenuBarWidth(this, f));
 for (auto* menu : findChildren<QMenu*>()) {
  if (menu) {
   menu->setFont(f);
  }
 }
 updateGeometry();
}

}
