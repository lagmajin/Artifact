module;
#include "../../include/Widgets/ArtifactToolOptionsBarOpaqueAccess.hpp"
#include "../../include/Widgets/ArtifactToolServiceOpaqueAccess.hpp"
#include "../../include/Widgets/ArtifactToolBarOpaqueAccess.hpp"
#include <utility>
#include <QAction>
#include <QActionGroup>
#include <QDebug>
#include <QFileInfo>
#include <QIcon>
#include <QLabel>
#include <QHBoxLayout>
#include <QPalette>
#include <QPixmap>
#include <QColor>
#include <QPainter>
#include <QProxyStyle>
#include <QStyleOption>
#include <QSizePolicy>
#include <QList>
#include <QMetaObject>
#include <QMenu>
#include <QPoint>
#include <QSignalBlocker>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QStyle>
#include <QThread>
#include <QToolBar>
#include <QToolButton>
#include <QWidget>
#include <vector>
#include <wobjectimpl.h>

module Widgets.ToolBar;

import Utils.Path;
import Icon.SvgToIcon;
import Widgets.ToolOptionsBar;
import Tool;
import Artifact.Tool.Manager;
import Artifact.Event.Workspace.Types;
import Event.Bus;
import Application.AppSettings;
import Artifact.Workspace.Modes;
import Settings.Accessibility;

namespace {

// Local chrome styling only; keep the application style and event routing intact.
class ToolbarSurfaceStyle final : public QProxyStyle {
public:
  void drawControl(ControlElement element, const QStyleOption *option,
                   QPainter *painter, const QWidget *widget = nullptr) const override {
    if (element == CE_ToolBar) {
      painter->fillRect(option->rect, option->palette.window());
      return;
    }
    QProxyStyle::drawControl(element, option, painter, widget);
  }
  void drawPrimitive(PrimitiveElement element, const QStyleOption *option,
                     QPainter *painter, const QWidget *widget = nullptr) const override {
    if (element == PE_PanelButtonTool) {
      const bool active = option->state & (State_On | State_Sunken);
      if (active || (option->state & State_MouseOver)) {
        const QRect buttonRect = option->rect.adjusted(2, 2, -2, -2);
        painter->fillRect(buttonRect,
                          active ? QColor(22, 63, 77) : QColor(42, 46, 51));
        if (active) {
          QPen accentPen(QColor(94, 210, 234), 1.0);
          painter->setPen(accentPen);
          painter->setBrush(Qt::NoBrush);
          painter->drawRect(buttonRect.adjusted(0, 0, -1, -1));
        }
      }
      return;
    }
    if (element == PE_IndicatorToolBarSeparator) {
      painter->setPen(QPen(QColor(63, 68, 74), 1.0));
      const int x = option->rect.center().x();
      painter->drawLine(x, option->rect.top() + 7,
                        x, option->rect.bottom() - 7);
      return;
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
  }
};

constexpr auto kToolbarIconHome = "Studio/toolbar_home_surface.svg";
constexpr auto kToolbarIconSelect = "Studio/toolbar_tool_select.svg";
constexpr auto kToolbarIconHand = "Studio/toolbar_tool_hand.svg";
constexpr auto kToolbarIconZoom = "Studio/toolbar_tool_zoom.svg";
constexpr auto kToolbarIconMove = "Studio/toolbar_tool_move.svg";
constexpr auto kToolbarIconRotate = "Studio/toolbar_tool_rotate.svg";
constexpr auto kToolbarIconScale = "Studio/toolbar_tool_scale.svg";
constexpr auto kToolbarIconCamera = "Studio/toolbar_tool_camera.svg";
constexpr auto kToolbarIconAnchor = "Studio/toolbar_tool_anchor.svg";
constexpr auto kToolbarIconShape = "Studio/toolbar_tool_shape.svg";
constexpr auto kToolbarIconPen = "Studio/toolbar_tool_pen.svg";
constexpr auto kToolbarIconText = "Studio/toolbar_tool_text.svg";
constexpr auto kToolbarIconBrush = "Studio/toolbar_tool_brush.svg";
constexpr auto kToolbarIconClone = "Studio/toolbar_tool_clone.svg";
constexpr auto kToolbarIconEraser = "Studio/toolbar_tool_eraser.svg";
constexpr auto kToolbarIconPuppet = "Studio/toolbar_tool_puppet.svg";
constexpr auto kToolbarIconScrubPreview = "Studio/toolbar_tool_scrub_preview.svg";
constexpr auto kToolbarIconZoomIn = "Studio/toolbar_zoom_in.svg";
constexpr auto kToolbarIconZoomOut = "Studio/toolbar_zoom_out.svg";
constexpr auto kToolbarIconZoom100 = "Studio/toolbar_zoom_100.svg";
constexpr auto kToolbarIconZoomFit = "Studio/toolbar_zoom_fit.svg";
constexpr auto kToolbarIconGridOn = "Studio/toolbar_grid_on.svg";
constexpr auto kToolbarIconGridOff = "Studio/toolbar_grid_off.svg";
constexpr auto kToolbarIconGuidesOn = "Studio/toolbar_guides_on.svg";
constexpr auto kToolbarIconGuidesOff = "Studio/toolbar_guides_off.svg";
constexpr auto kToolbarIconViewNormal = "Studio/toolbar_view_normal.svg";
constexpr auto kToolbarIconViewGrid = "Studio/toolbar_view_grid.svg";
constexpr auto kToolbarIconViewDetail = "Studio/toolbar_view_detail.svg";

// ショートカットをリッチフォーマットに変換
QString formatShortcutForTooltip(const QKeySequence &shortcut) {
  const QString text = shortcut.toString(QKeySequence::NativeText);
  if (text.isEmpty()) {
    return QString();
  }

  // キーを個別にフォーマット: "Ctrl+Z" -> "<kbd>Ctrl</kbd>+<kbd>Z</kbd>"
  QString result;
  const auto parts = text.split('+');
  for (int i = 0; i < parts.size(); ++i) {
    if (i > 0) {
      result += '+';
    }
    result += QString("<kbd style='background:#555;color:#fff;padding:1px "
                      "4px;border-radius:2px;'>%1</kbd>")
                  .arg(parts[i].toHtmlEscaped());
  }
  return result;
}

// リッチツールチップテキスト生成
QString createRichTooltip(const QString &toolName,
                          const QKeySequence &shortcut) {
  const QString shortcutHtml = formatShortcutForTooltip(shortcut);
  if (shortcutHtml.isEmpty()) {
    return QString("<div style='padding:4px;'>%1</div>").arg(toolName);
  }
  return QString("<div style='padding:4px;'>"
                 "<div style='font-weight:bold;margin-bottom:2px;'>%1</div>"
                 "<div style='color:#888;font-size:11px;'>%2</div>"
                 "</div>")
      .arg(toolName, shortcutHtml);
}

QString toolLabelForType(Artifact::ToolType type)
{
  switch (type) {
    case Artifact::ToolType::Selection:   return QStringLiteral("選択");
    case Artifact::ToolType::Hand:        return QStringLiteral("手のひら");
    case Artifact::ToolType::Zoom:        return QStringLiteral("ズーム");
    case Artifact::ToolType::Rotation:    return QStringLiteral("回転");
    case Artifact::ToolType::AnchorPoint: return QStringLiteral("アンカー");
    case Artifact::ToolType::MotionSketch: return QStringLiteral("モーションスケッチ");
    case Artifact::ToolType::Puppet: return QStringLiteral("パペット");
    case Artifact::ToolType::ScrubPreview: return QStringLiteral("スクラブ");
    case Artifact::ToolType::Pen:         return QStringLiteral("ペン");
    case Artifact::ToolType::Text:        return QStringLiteral("テキスト");
    case Artifact::ToolType::Shape:       return QStringLiteral("シェイプ");
    case Artifact::ToolType::Rectangle:   return QStringLiteral("シェイプ");
    case Artifact::ToolType::Ellipse:     return QStringLiteral("楕円");
    case Artifact::ToolType::Move:        return QStringLiteral("移動");
    case Artifact::ToolType::Scale:       return QStringLiteral("スケール");
    case Artifact::ToolType::Brush:       return QStringLiteral("ブラシ");
    case Artifact::ToolType::Fill:        return QStringLiteral("塗りつぶし");
    case Artifact::ToolType::RotoBrush:   return QStringLiteral("ロトブラシ");
    case Artifact::ToolType::Clone:       return QStringLiteral("コピースタンプ");
    case Artifact::ToolType::Eraser:      return QStringLiteral("消しゴム");
    case Artifact::ToolType::RigSelect:   return QStringLiteral("リグ選択");
    case Artifact::ToolType::RigWeight:   return QStringLiteral("ウェイト");
    case Artifact::ToolType::TrackPoint:  return QStringLiteral("トラックポイント");
    case Artifact::ToolType::Camera:      return QStringLiteral("カメラ");
    default:                              return {};
  }
}

QIcon loadIconWithFallback(const QString &fileName) {
  const auto tryPath = [](const QString &path) -> QIcon {
    const QIcon icon = ArtifactCore::svgToQIcon(path, QSize(32, 32));
    return icon.isNull() ? QIcon() : icon;
  };

  const auto tryIconNames = [&](const QString &name) -> QIcon {
    const QStringList candidates = {
        name,
        name.startsWith(QStringLiteral("Material/"))
            ? QStringLiteral("MaterialVS/neutral/") + QFileInfo(name).fileName()
            : QString()};
    for (const auto &candidate : candidates) {
      if (candidate.isEmpty()) {
        continue;
      }
      const QString resourcePath =
          ArtifactCore::resolveIconResourcePath(candidate);
      if (QIcon icon = tryPath(resourcePath); !icon.isNull()) {
        return icon;
      }
      const QString filePath = ArtifactCore::resolveIconPath(candidate);
      if (QIcon icon = tryPath(filePath); !icon.isNull()) {
        return icon;
      }
    }
    return QIcon();
  };

  if (QIcon icon = tryIconNames(fileName); !icon.isNull()) {
    return icon;
  }

  qWarning().noquote() << "[ArtifactToolBar] icon load failed:"
                       << "requested=" << fileName;
  return QIcon();
}

QIcon loadIconWithFallback(const QStringList &fileNames) {
  for (const auto &fileName : fileNames) {
    const QIcon icon = loadIconWithFallback(fileName);
    if (!icon.isNull()) {
      return icon;
    }
    if (fileName.startsWith(QStringLiteral("Studio/"))) {
      return QIcon();
    }
  }
  return QIcon();
}
} // namespace

namespace Artifact {

W_OBJECT_IMPL(ArtifactToolBar)

class ArtifactToolBar::Impl {
public:
  Impl(ArtifactToolBar *parent);
  ~Impl();

  ArtifactToolBar *toolBar = nullptr;

  // Tool actions
  QActionGroup *toolsGroup_ = nullptr;
  QAction *homeAction_ = nullptr;
  QAction *selectTool_ = nullptr;
  QAction *handTool_ = nullptr;
  QAction *zoomTool_ = nullptr;
  QAction *moveTool_ = nullptr;
  QAction *rotationTool_ = nullptr;
  QAction *scaleTool_ = nullptr;
  QAction *cameraTool_ = nullptr;
  QAction *panBehindTool_ = nullptr;
  QAction *shapeTool_ = nullptr;
  QAction *ellipseTool_ = nullptr;
  QAction *penTool_ = nullptr;
  QAction *textTool_ = nullptr;
  QAction *brushTool_ = nullptr;
  QAction *fillTool_ = nullptr;
  QAction *rotoBrushTool_ = nullptr;
  QAction *cloneStampTool_ = nullptr;
  QAction *eraserTool_ = nullptr;
  QAction *puppetTool_ = nullptr;
  QAction *rigSelectTool_ = nullptr;
  QAction *rigWeightTool_ = nullptr;
  QAction *trackPointTool_ = nullptr;
  QAction *motionSketchTool_ = nullptr;
  QAction *scrubPreviewTool_ = nullptr;

  // Zoom actions
  QAction *zoomInAction_ = nullptr;
  QAction *zoomOutAction_ = nullptr;
  QAction *zoom100Action_ = nullptr;
  QAction *zoomFitAction_ = nullptr;

  // Grid/Guide actions
  QAction *gridToggleAction_ = nullptr;
  QAction *guideToggleAction_ = nullptr;

  // View mode actions
  QActionGroup *viewModeGroup_ = nullptr;
  QAction *normalViewAction_ = nullptr;
  QAction *gridViewAction_ = nullptr;
  QAction *detailViewAction_ = nullptr;

  float currentZoomLevel_ = 1.0f;
  bool gridVisible_ = true;
  bool guideVisible_ = true;

  // New members for toolbar improvements
  ToolBarDisplayMode displayMode_ = ToolBarDisplayMode::Compact;
  QLabel *currentToolIcon_ = nullptr;
  QLabel *currentToolLabel_ = nullptr;
  ToolbarSurfaceStyle *surfaceStyle_ = nullptr;
  struct ToolGroup {
    QToolButton *button;
    QList<QAction *> actions;
  };
  QList<ToolGroup> groupedTools_;
  WorkspaceMode workspaceMode_ = WorkspaceMode::Default;
  ArtifactToolOptionsBar *toolOptionsBar_ = nullptr;
  ArtifactCore::EventBus eventBus_ = ArtifactCore::globalEventBus();
  std::vector<ArtifactCore::EventBus::Subscription> eventBusSubscriptions_;

  // Tool name to shortcut mapping for rich tooltips
  struct ToolInfo {
    QAction *action;
    QString toolName;
    QKeySequence shortcut;
  };
  QList<ToolInfo> toolInfos_;

  // Actions list for responsive display
  struct ActionSection {
    QList<QAction *> actions;
    QList<QAction *> primaryActions;   // Always visible in compact mode
    QList<QAction *> secondaryActions; // Hidden in compact mode
  };
  ActionSection toolActions_;
  ActionSection *currentSection_ = nullptr;
  QAction *moreActionsButton_ = nullptr;
  QMenu *moreActionsMenu_ = nullptr;

  void updateDisplayMode();
  void buildToolInfoList();
  void setupMoreActionsMenu();
  void arrangeToolRail();
  void styleButtons();
};

ArtifactToolBar::Impl::Impl(ArtifactToolBar *parent) : toolBar(parent) {}

ArtifactToolBar::Impl::~Impl() {}

ArtifactToolBar::ArtifactToolBar(QWidget *parent)
    : QToolBar(parent), impl_(new Impl(this)) {
  setAccessibleName(QStringLiteral("Main tool bar"));
  setAccessibleDescription(
      QStringLiteral("Choose editing tools and viewport display controls"));
  setIconSize(QSize(Artifact::Accessibility::scaledSize(24),
                    Artifact::Accessibility::scaledSize(24)));
  setFixedHeight(Artifact::Accessibility::scaledSize(44));
  impl_->surfaceStyle_ = new ToolbarSurfaceStyle;
  impl_->surfaceStyle_->setParent(this);
  setStyle(impl_->surfaceStyle_);
  QPalette surface = palette();
  surface.setColor(QPalette::Window, QColor(23, 25, 28));
  surface.setColor(QPalette::Button, QColor(23, 25, 28));
  surface.setColor(QPalette::Base, QColor(17, 19, 22));
  surface.setColor(QPalette::Light, QColor(67, 72, 78));
  surface.setColor(QPalette::Mid, QColor(49, 53, 58));
  surface.setColor(QPalette::Dark, QColor(12, 14, 16));
  surface.setColor(QPalette::WindowText, QColor(235, 238, 242));
  surface.setColor(QPalette::ButtonText, QColor(235, 238, 242));
  surface.setColor(QPalette::Disabled, QPalette::WindowText,
                   QColor(119, 125, 132));
  surface.setColor(QPalette::Disabled, QPalette::ButtonText,
                   QColor(119, 125, 132));
  surface.setColor(QPalette::Highlight, QColor(22, 63, 77));
  surface.setColor(QPalette::HighlightedText, QColor(94, 210, 234));
  setPalette(surface);
  setToolButtonStyle(Qt::ToolButtonIconOnly);
  setMovable(false);
  setFloatable(false);

  impl_->toolsGroup_ = new QActionGroup(this);
  impl_->toolsGroup_->setExclusive(true);

  auto createTool = [this](QAction *&action, const QStringList &iconCandidates,
                           const QString &text, const QString &tooltip,
                           const QKeySequence &shortcut) {
    action = new QAction(this);
    action->setIcon(loadIconWithFallback(iconCandidates));
    action->setText(text);
    // Use rich tooltip with shortcut visualization
    action->setToolTip(createRichTooltip(tooltip, shortcut));
    // Keep the action description available through the main window status bar
    // so the operation is discoverable without relying on hover-only tooltips.
    action->setStatusTip(tooltip);
    action->setShortcut(shortcut);
    action->setCheckable(true);
    impl_->toolsGroup_->addAction(action);
    addAction(action);

    // Track for responsive display
    impl_->toolInfos_.push_back({action, text, shortcut});
    impl_->toolActions_.actions.append(action);
    // Primary tools are always visible; secondary tools can be hidden
    impl_->toolActions_.primaryActions.append(action);
  };

  // Main tool actions
  impl_->homeAction_ = new QAction(this);
  impl_->homeAction_->setIcon(loadIconWithFallback(
      QStringList{QString::fromLatin1(kToolbarIconHome),
                  QStringLiteral("MaterialVS/colored/E3E3E3/start.svg"),
                  QStringLiteral("MaterialVS/neutral/start.svg"),
                  QStringLiteral("Png/home.png")}));
  impl_->homeAction_->setToolTip("ホーム");
  impl_->homeAction_->setStatusTip(QStringLiteral("ホームに戻る"));
  addAction(impl_->homeAction_);

  addSeparator();

  createTool(impl_->selectTool_,
             QStringList{QString::fromLatin1(kToolbarIconSelect),
                         QStringLiteral("MaterialVS/neutral/arrow_right.svg"),
                         QStringLiteral("Material/arrow_right.svg")},
             "選択", "選択ツール (V)", QKeySequence(Qt::Key_V));
  createTool(impl_->handTool_,
             QStringList{QString::fromLatin1(kToolbarIconHand),
                         QStringLiteral("MaterialVS/neutral/pan_tool_alt.svg"),
                         QStringLiteral("Material/pan_tool_alt.svg")},
             "手のひら", "手のひらツール (H)", QKeySequence(Qt::Key_H));
  createTool(impl_->zoomTool_,
             QStringList{QString::fromLatin1(kToolbarIconZoom),
                         QStringLiteral("MaterialVS/neutral/zoom_in.svg"),
                         QStringLiteral("Material/zoom_in.svg")},
             "ズーム", "ズームツール (Z)", QKeySequence(Qt::Key_Z));
  createTool(impl_->moveTool_,
             QStringList{QString::fromLatin1(kToolbarIconMove),
                         QStringLiteral("MaterialVS/neutral/arrow_right.svg"),
                         QStringLiteral("Material/arrow_right.svg")},
             "移動", "移動ツール (Viewport: G)", QKeySequence());
  createTool(impl_->rotationTool_,
             QStringList{QString::fromLatin1(kToolbarIconRotate),
                         QStringLiteral("MaterialVS/neutral/transform.svg"),
                         QStringLiteral("Material/transform.svg")},
             "回転", "回転ツール (Viewport: R)", QKeySequence());
  createTool(impl_->scaleTool_,
             QStringList{QString::fromLatin1(kToolbarIconScale),
                         QStringLiteral("MaterialVS/neutral/zoom_in.svg"),
                         QStringLiteral("Material/zoom_in.svg")},
             "スケール", "スケールツール (Viewport: S)", QKeySequence());
  createTool(impl_->cameraTool_,
             QStringList{QString::fromLatin1(kToolbarIconCamera),
                         QStringLiteral("MaterialVS/neutral/camera_alt.svg"),
                         QStringLiteral("Material/camera_alt.svg")},
             "カメラ", "統合カメラーツール (C)", QKeySequence(Qt::Key_C));
  createTool(impl_->panBehindTool_,
             QStringList{QString::fromLatin1(kToolbarIconAnchor),
                         QStringLiteral("MaterialVS/neutral/push_pin.svg"),
                         QStringLiteral("Material/push_pin.svg")},
             "アンカー", "アンカーポイントツール (Y)", QKeySequence(Qt::Key_Y));

  addSeparator();

  createTool(impl_->shapeTool_,
             QStringList{QString::fromLatin1(kToolbarIconShape),
                         QStringLiteral("MaterialVS/neutral/crop.svg"),
                         QStringLiteral("Material/crop.svg")},
             "シェイプ", "シェイプツール (Q)", QKeySequence(Qt::Key_Q));
  createTool(impl_->ellipseTool_,
             QStringList{QString::fromLatin1(kToolbarIconShape),
                         QStringLiteral("MaterialVS/neutral/circle.svg"),
                         QStringLiteral("Material/circle.svg")},
             "楕円", "楕円ツール (Shift+Q)",
             QKeySequence(Qt::SHIFT | Qt::Key_Q));
  createTool(impl_->penTool_,
             QStringList{QString::fromLatin1(kToolbarIconPen),
                         QStringLiteral("MaterialVS/neutral/draw.svg"),
                         QStringLiteral("Material/draw.svg")},
             "ペン", "ペンツール", QKeySequence());
  createTool(impl_->textTool_,
             QStringList{QString::fromLatin1(kToolbarIconText),
                         QStringLiteral("MaterialVS/neutral/title.svg"),
                         QStringLiteral("Material/title.svg")},
             "テキスト", "横書き文字ツール (Ctrl+T)",
             QKeySequence(Qt::CTRL | Qt::Key_T));
  createTool(impl_->brushTool_,
             QStringList{QString::fromLatin1(kToolbarIconBrush),
                         QStringLiteral("MaterialVS/neutral/brush.svg"),
                         QStringLiteral("Material/brush.svg")},
             "ブラシ", "ブラシツール (Ctrl+B)",
             QKeySequence(Qt::CTRL | Qt::Key_B));
  createTool(impl_->fillTool_,
             QStringList{QStringLiteral("Studio/toolbar_tool_fill.svg")},
             "塗りつぶし", "連結領域を前景色で塗りつぶす", QKeySequence());
  createTool(impl_->rotoBrushTool_,
             QStringList{QString::fromLatin1(kToolbarIconBrush),
                         QStringLiteral("MaterialVS/neutral/brush.svg"),
                         QStringLiteral("Material/brush.svg")},
             "ロトブラシ", "前景・背景ストロークでマスクを作成するロトブラシ",
             QKeySequence());
  createTool(impl_->cloneStampTool_,
             QStringList{QString::fromLatin1(kToolbarIconClone),
                         QStringLiteral("MaterialVS/neutral/content_copy.svg"),
                         QStringLiteral("Material/content_copy.svg")},
             "コピースタンプ", "コピースタンプツール (Ctrl+B)", QKeySequence());
  createTool(impl_->eraserTool_,
             QStringList{QString::fromLatin1(kToolbarIconEraser),
                         QStringLiteral("MaterialVS/neutral/delete.svg"),
                         QStringLiteral("Material/delete.svg")},
             "消しゴム", "消しゴムツール (Ctrl+B)", QKeySequence());
  createTool(impl_->puppetTool_,
             QStringList{QString::fromLatin1(kToolbarIconPuppet),
                         QStringLiteral("MaterialVS/neutral/push_pin.svg"),
                         QStringLiteral("Material/push_pin.svg")},
             "パペット", "パペットピンツール (Ctrl+P)",
             QKeySequence(Qt::CTRL | Qt::Key_P));
  createTool(impl_->rigSelectTool_,
             QStringList{QString::fromLatin1(kToolbarIconPuppet),
                         QStringLiteral("MaterialVS/neutral/account_tree.svg"),
                         QStringLiteral("Material/account_tree.svg")},
             "リグ選択", "リグのボーンとコントロールを選択", QKeySequence());
  createTool(impl_->rigWeightTool_,
             QStringList{QString::fromLatin1(kToolbarIconBrush),
                         QStringLiteral("MaterialVS/neutral/colorize.svg"),
                         QStringLiteral("Material/colorize.svg")},
             "ウェイト", "リグのウェイトをペイント", QKeySequence());
  impl_->rigSelectTool_->setStatusTip(
      QStringLiteral("Select rig bones and controls, then drag bones to pose them."));
  impl_->rigWeightTool_->setStatusTip(
      QStringLiteral("Inspect the selected bone's mesh weight heatmap."));
  createTool(impl_->trackPointTool_,
             QStringList{QString::fromLatin1(kToolbarIconCamera),
                         QStringLiteral("MaterialVS/neutral/track_changes.svg"),
                         QStringLiteral("Material/track_changes.svg")},
             "トラックポイント", "ポイントトラッキングツール (T)",
             QKeySequence(Qt::Key_T));
  impl_->trackPointTool_->setStatusTip(
      QStringLiteral("Place a tracking point in the composition viewer and track it across frames."));
  createTool(impl_->scrubPreviewTool_,
             QStringList{QString::fromLatin1(kToolbarIconScrubPreview),
                         QStringLiteral("MaterialVS/neutral/pan_tool_alt.svg"),
                         QStringLiteral("Material/pan_tool_alt.svg")},
             "スクラブ", "スクラブプレビューツール", QKeySequence());

  // Set default tool
  impl_->selectTool_->setChecked(true);

  // Separator
  addSeparator();

  // Zoom actions
  impl_->zoomInAction_ = new QAction("+");
  impl_->zoomInAction_->setIcon(loadIconWithFallback(
      QStringList{QString::fromLatin1(kToolbarIconZoomIn),
                  QStringLiteral("Material/zoom_in.svg")}));
  impl_->zoomInAction_->setToolTip("Zoom In (Ctrl++)");
  impl_->zoomInAction_->setIconText("Zoom In");

  impl_->zoomOutAction_ = new QAction("-");
  impl_->zoomOutAction_->setIcon(loadIconWithFallback(
      QStringList{QString::fromLatin1(kToolbarIconZoomOut),
                  QStringLiteral("Material/zoom_out.svg")}));
  impl_->zoomOutAction_->setToolTip("Zoom Out (Ctrl+-)");
  impl_->zoomOutAction_->setIconText("Zoom Out");

  impl_->zoom100Action_ = new QAction("100%");
  impl_->zoom100Action_->setIcon(loadIconWithFallback(
      QStringList{QString::fromLatin1(kToolbarIconZoom100),
                  QStringLiteral("Material/aspect_ratio.svg")}));
  impl_->zoom100Action_->setToolTip("Reset Zoom (Ctrl+0)");
  impl_->zoom100Action_->setIconText("100%");

  impl_->zoomFitAction_ = new QAction("Fit");
  impl_->zoomFitAction_->setIcon(loadIconWithFallback(
      QStringList{QString::fromLatin1(kToolbarIconZoomFit),
                  QStringLiteral("Material/fit_screen.svg")}));
  impl_->zoomFitAction_->setToolTip("Fit Window");
  impl_->zoomFitAction_->setIconText("Fit");

  addAction(impl_->zoomInAction_);
  addAction(impl_->zoomOutAction_);
  addAction(impl_->zoom100Action_);
  addAction(impl_->zoomFitAction_);

  // Separator
  addSeparator();

  // Grid/Guide actions
  impl_->gridToggleAction_ = new QAction("Grid");
  impl_->gridToggleAction_->setCheckable(true);
  impl_->gridToggleAction_->setIcon(
      loadIconWithFallback(QString::fromLatin1(kToolbarIconGridOn)));
  impl_->gridToggleAction_->setToolTip("Show Grid");
  impl_->gridToggleAction_->setIconText("Grid");

  impl_->guideToggleAction_ = new QAction("Guide");
  impl_->guideToggleAction_->setCheckable(true);
  impl_->guideToggleAction_->setIcon(
      loadIconWithFallback(QString::fromLatin1(kToolbarIconGuidesOn)));
  impl_->guideToggleAction_->setToolTip("Show Guide Lines");
  impl_->guideToggleAction_->setIconText("Guide");

  addAction(impl_->gridToggleAction_);
  addAction(impl_->guideToggleAction_);

  // Separator
  addSeparator();

  // View mode actions
  impl_->viewModeGroup_ = new QActionGroup(this);

  impl_->normalViewAction_ = new QAction("Normal");
  impl_->normalViewAction_->setCheckable(true);
  impl_->normalViewAction_->setChecked(true);
  impl_->normalViewAction_->setIcon(
      loadIconWithFallback(QString::fromLatin1(kToolbarIconViewNormal)));
  impl_->normalViewAction_->setToolTip("Normal View");
  impl_->normalViewAction_->setIconText("Normal");

  impl_->gridViewAction_ = new QAction("Grid");
  impl_->gridViewAction_->setCheckable(true);
  impl_->gridViewAction_->setIcon(
      loadIconWithFallback(QString::fromLatin1(kToolbarIconViewGrid)));
  impl_->gridViewAction_->setToolTip("Grid View");
  impl_->gridViewAction_->setIconText("Grid");

  impl_->detailViewAction_ = new QAction("Detail");
  impl_->detailViewAction_->setCheckable(true);
  impl_->detailViewAction_->setIcon(
      loadIconWithFallback(QString::fromLatin1(kToolbarIconViewDetail)));
  impl_->detailViewAction_->setToolTip("Detail View");
  impl_->detailViewAction_->setIconText("Detail");

  impl_->viewModeGroup_->addAction(impl_->normalViewAction_);
  impl_->viewModeGroup_->addAction(impl_->gridViewAction_);
  impl_->viewModeGroup_->addAction(impl_->detailViewAction_);

  addAction(impl_->normalViewAction_);
  addAction(impl_->gridViewAction_);
  addAction(impl_->detailViewAction_);

  // Connect signals
  QObject::connect(impl_->homeAction_, &QAction::triggered, this,
                   []() {
                     ArtifactCore::globalEventBus().publish(
                         CompositionViewCommandRequestedEvent{
                             CompositionViewCommandKind::Reset});
                   });

  auto setTool = [](ToolType type) {
    EditMode editMode = EditMode::Transform;
    switch (type) {
    case ToolType::Hand:
    case ToolType::Zoom:
    case ToolType::ScrubPreview:
      editMode = EditMode::View;
      break;
    case ToolType::Pen:
      editMode = EditMode::Mask;
      break;
    case ToolType::Brush:
    case ToolType::Fill:
    case ToolType::RotoBrush:
    case ToolType::Clone:
    case ToolType::Eraser:
      editMode = EditMode::Paint;
      break;
    case ToolType::Shape:
    case ToolType::Rectangle:
    case ToolType::Ellipse:
    case ToolType::Text:
      editMode = EditMode::Shape;
      break;
    default:
      break;
    }
    if (applicationSetToolServiceStateForWindow(
            static_cast<int>(editMode), static_cast<int>(type))) {
      return;
    }
    ArtifactCore::globalEventBus().publish<ToolChangedEvent>(ToolChangedEvent{type});
  };

  QObject::connect(impl_->toolsGroup_, &QActionGroup::triggered, this,
                   [this, setTool](QAction *action) {
                     if (!action) {
                       return;
                     }
                     setCurrentTool(action->text());
                     if (action == impl_->selectTool_) {
                       setTool(ToolType::Selection);
                     } else if (action == impl_->handTool_) {
                       setTool(ToolType::Hand);
                     } else if (action == impl_->zoomTool_) {
                       setTool(ToolType::Zoom);
                     } else if (action == impl_->moveTool_) {
                       setTool(ToolType::Move);
                     } else if (action == impl_->rotationTool_) {
                       setTool(ToolType::Rotation);
                     } else if (action == impl_->scaleTool_) {
                       setTool(ToolType::Scale);
                     } else if (action == impl_->cameraTool_) {
                       setTool(ToolType::Camera);
                       cameraToolRequested();
                     } else if (action == impl_->panBehindTool_) {
                       setTool(ToolType::AnchorPoint);
                     } else if (action == impl_->shapeTool_) {
                       setTool(ToolType::Rectangle);
                     } else if (action == impl_->ellipseTool_) {
                       setTool(ToolType::Ellipse);
                     } else if (action == impl_->penTool_) {
                       setTool(ToolType::Pen);
                     } else if (action == impl_->textTool_) {
                       setTool(ToolType::Text);
                    } else if (action == impl_->brushTool_) {
                       setTool(ToolType::Brush);
                    } else if (action == impl_->fillTool_) {
                       setTool(ToolType::Fill);
                    } else if (action == impl_->rotoBrushTool_) {
                       setTool(ToolType::RotoBrush);
                     } else if (action == impl_->cloneStampTool_) {
                      setTool(ToolType::Clone);
                     } else if (action == impl_->eraserTool_) {
                       setTool(ToolType::Eraser);
                     } else if (action == impl_->puppetTool_) {
                       setTool(ToolType::Puppet);
                     } else if (action == impl_->rigSelectTool_) {
                       setTool(ToolType::RigSelect);
                    } else if (action == impl_->rigWeightTool_) {
                       setTool(ToolType::RigWeight);
                     } else if (action == impl_->trackPointTool_) {
                       setTool(ToolType::TrackPoint);
                     } else if (action == impl_->motionSketchTool_) {
                       setTool(ToolType::MotionSketch);
                     } else if (action == impl_->scrubPreviewTool_) {
                       setTool(ToolType::ScrubPreview);
                     }
                   });

  QObject::connect(impl_->zoomInAction_, &QAction::triggered, this,
                   []() {
                     ArtifactCore::globalEventBus().publish(
                         CompositionViewCommandRequestedEvent{
                             CompositionViewCommandKind::ZoomIn});
                   });

  QObject::connect(impl_->zoomOutAction_, &QAction::triggered, this,
                   []() {
                     ArtifactCore::globalEventBus().publish(
                         CompositionViewCommandRequestedEvent{
                             CompositionViewCommandKind::ZoomOut});
                   });

  QObject::connect(impl_->zoom100Action_, &QAction::triggered, this,
                   []() {
                     ArtifactCore::globalEventBus().publish(
                         CompositionViewCommandRequestedEvent{
                             CompositionViewCommandKind::Zoom100});
                   });

  QObject::connect(impl_->zoomFitAction_, &QAction::triggered, this,
                   []() {
                     ArtifactCore::globalEventBus().publish(
                         CompositionViewCommandRequestedEvent{
                             CompositionViewCommandKind::ZoomFit});
                   });

  QObject::connect(
      impl_->gridToggleAction_, &QAction::triggered, this,
      [this](bool checked) {
        impl_->gridToggleAction_->setIcon(loadIconWithFallback(
            checked ? QString::fromLatin1(kToolbarIconGridOn)
                    : QString::fromLatin1(kToolbarIconGridOff)));
        ArtifactCore::globalEventBus().publish(
            CompositionViewCommandRequestedEvent{
                CompositionViewCommandKind::SetGridVisible, checked});
        if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
          settings->setToolbarShowGrid(checked);
        }
      });

  QObject::connect(impl_->guideToggleAction_, &QAction::triggered, this,
                   [this](bool checked) {
                     impl_->guideToggleAction_->setIcon(loadIconWithFallback(
                         checked ? QString::fromLatin1(kToolbarIconGuidesOn)
                                 : QString::fromLatin1(kToolbarIconGuidesOff)));
                     ArtifactCore::globalEventBus().publish(
                         CompositionViewCommandRequestedEvent{
                             CompositionViewCommandKind::SetGuidesVisible,
                             checked});
                     if (auto *settings =
                             ArtifactCore::ArtifactAppSettings::instance()) {
                       settings->setToolbarShowGuide(checked);
                     }
                   });

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<ToolChangedEvent>(
          [this](const ToolChangedEvent &event) {
            if (!impl_) {
              return;
            }
            const QString toolLabel = toolLabelForType(event.toolType);
            if (!toolLabel.isEmpty()) {
              setCurrentTool(toolLabel);
            }
          }));

  impl_->arrangeToolRail();
  setCurrentTool(QStringLiteral("選択"));
  refreshFromApplicationState();
  if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
    const bool showGrid = settings->toolbarShowGrid();
    const bool showGuides = settings->toolbarShowGuide();
    impl_->gridToggleAction_->setChecked(showGrid);
    impl_->gridToggleAction_->setIcon(
        loadIconWithFallback(showGrid ? QString::fromLatin1(kToolbarIconGridOn)
                                      : QString::fromLatin1(kToolbarIconGridOff)));
    impl_->guideToggleAction_->setChecked(showGuides);
    impl_->guideToggleAction_->setIcon(loadIconWithFallback(
        showGuides ? QString::fromLatin1(kToolbarIconGuidesOn)
                   : QString::fromLatin1(kToolbarIconGuidesOff)));
  } else {
    impl_->gridToggleAction_->setChecked(true);
    impl_->guideToggleAction_->setChecked(true);
  }

  // QAction text is not consistently exposed by screen readers when the
  // toolbar is icon-only.  Mirror the existing action labels onto the actual
  // tool buttons without changing the visual presentation.
  for (auto *action : actions()) {
    auto *button = qobject_cast<QToolButton *>(widgetForAction(action));
    if (!button || action->text().isEmpty()) {
      continue;
    }
    if (button->accessibleName().isEmpty()) {
      button->setAccessibleName(action->text());
    }
    if (button->accessibleDescription().isEmpty() &&
        !action->toolTip().isEmpty()) {
      button->setAccessibleDescription(action->toolTip());
    }
  }
  setAutoFillBackground(true);
}

ArtifactToolBar::~ArtifactToolBar() { delete impl_; }

void ArtifactToolBar::setCompactMode(bool enabled) {
  setDisplayMode(enabled ? ToolBarDisplayMode::Compact : ToolBarDisplayMode::IconsOnly);
}

void ArtifactToolBar::setTextUnderIcon(bool enabled) {
  setDisplayMode(enabled ? ToolBarDisplayMode::Full : ToolBarDisplayMode::Compact);
}

void ArtifactToolBar::setZoomLevel(float zoomPercent) {
  impl_->currentZoomLevel_ = zoomPercent;
  if (impl_->zoom100Action_) {
    impl_->zoom100Action_->setText(
        QString("%1%").arg(static_cast<int>(zoomPercent)));
  }
}

void ArtifactToolBar::setGridVisible(bool visible) {
  impl_->gridVisible_ = visible;
  if (impl_->gridToggleAction_) {
    impl_->gridToggleAction_->setChecked(visible);
    impl_->gridToggleAction_->setIcon(loadIconWithFallback(
        visible ? QString::fromLatin1(kToolbarIconGridOn)
                : QString::fromLatin1(kToolbarIconGridOff)));
  }
  if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
    settings->setToolbarShowGrid(visible);
  }
}

void ArtifactToolBar::setGuideVisible(bool visible) {
  impl_->guideVisible_ = visible;
  if (impl_->guideToggleAction_) {
    impl_->guideToggleAction_->setChecked(visible);
    impl_->guideToggleAction_->setIcon(loadIconWithFallback(
        visible ? QString::fromLatin1(kToolbarIconGuidesOn)
                : QString::fromLatin1(kToolbarIconGuidesOff)));
  }
  if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
    settings->setToolbarShowGuide(visible);
  }
}

void ArtifactToolBar::setActionEnabledAnimated(QAction *action, bool enabled) {
  if (!action)
    return;

  // アニメーション付きで有効/無効を切り替え
  // シンプルに即時切り替え（アニメーションはオプション）
  action->setEnabled(enabled);

  // アニメーションが必要ならQPropertyAnimationを使用
  // QPropertyAnimation* anim = new QPropertyAnimation(action, "enabled");
  // anim->setDuration(200);
  // anim->setStartValue(action->isEnabled());
  // anim->setEndValue(enabled);
  // anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void ArtifactToolBar::lockHeight(bool locked /*= true*/) {
  if (locked) {
    setFixedHeight(Artifact::Accessibility::scaledSize(44));
  } else {
    // 高さを可変に戻す
    setMinimumHeight(Artifact::Accessibility::scaledSize(44));
    setMaximumHeight(QWIDGETSIZE_MAX);
  }
}

// ============================================================================
// New methods for toolbar improvements
// ============================================================================

void ArtifactToolBar::Impl::styleButtons() {
  for (auto *action : toolBar->actions()) {
    if (auto *button = qobject_cast<QToolButton *>(toolBar->widgetForAction(action))) {
      button->setStyle(surfaceStyle_);
      button->setAutoRaise(true);
      button->setMinimumSize(Accessibility::scaledSize(38), Accessibility::scaledSize(38));
      auto *displayedAction = button->defaultAction() ? button->defaultAction() : action;
      button->setAccessibleName(displayedAction->text());
      button->setAccessibleDescription(displayedAction->statusTip());
    }
  }
}

void ArtifactToolBar::Impl::arrangeToolRail() {
  // Reuse the original QActions, including their shortcuts and tool-group routing.
  for (auto *action : toolBar->actions()) {
    toolBar->removeAction(action);
    if (action->isSeparator())
      delete action;
  }
  toolBar->addAction(homeAction_);
  toolBar->addSeparator();
  auto *indicator = new QWidget(toolBar);
  indicator->setFixedWidth(Accessibility::scaledSize(148));
  auto *layout = new QHBoxLayout(indicator);
  layout->setContentsMargins(8, 0, 8, 0);
  layout->setSpacing(8);
  currentToolIcon_ = new QLabel(indicator);
  currentToolIcon_->setFixedSize(Accessibility::scaledSize(24), Accessibility::scaledSize(24));
  currentToolLabel_ = new QLabel(indicator);
  currentToolLabel_->setAccessibleName(QStringLiteral("Current editing tool"));
  auto labelPalette = currentToolLabel_->palette();
  labelPalette.setColor(QPalette::WindowText, QColor(94, 210, 234));
  currentToolLabel_->setPalette(labelPalette);
  layout->addWidget(currentToolIcon_);
  layout->addWidget(currentToolLabel_, 1);
  toolBar->addWidget(indicator);
  toolBar->addSeparator();
  for (auto *action : {selectTool_, handTool_, zoomTool_})
    toolBar->addAction(action);
  toolBar->addSeparator();
  for (auto *action : {moveTool_, rotationTool_, scaleTool_})
    toolBar->addAction(action);
  toolBar->addSeparator();

  const auto addGroup = [this](QAction *primary, const QList<QAction *> &members) {
    toolBar->addAction(primary);
    auto *button = qobject_cast<QToolButton *>(toolBar->widgetForAction(primary));
    auto *menu = new QMenu(button);
    menu->addAction(primary);
    for (auto *member : members)
      menu->addAction(member);
    button->setMenu(menu);
    button->setPopupMode(QToolButton::MenuButtonPopup);
    if (toolsGroup_->actions().contains(primary)) {
      auto groupActions = members;
      groupActions.prepend(primary);
      groupedTools_.append({button, groupActions});
    }
  };
  addGroup(shapeTool_, {ellipseTool_});
  toolBar->addAction(penTool_);
  toolBar->addAction(textTool_);
  addGroup(brushTool_, {fillTool_, rotoBrushTool_, cloneStampTool_, eraserTool_});
  addGroup(cameraTool_, {trackPointTool_});

  toolActions_.secondaryActions = {panBehindTool_, ellipseTool_, fillTool_, rotoBrushTool_,
      cloneStampTool_, eraserTool_, puppetTool_, rigSelectTool_, rigWeightTool_,
      trackPointTool_, motionSketchTool_, scrubPreviewTool_};
  setupMoreActionsMenu();
  toolBar->addSeparator();
  auto *spacer = new QWidget(toolBar);
  spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  toolBar->addWidget(spacer);
  addGroup(zoomFitAction_, {zoomInAction_, zoomOutAction_, zoom100Action_});
  toolBar->addAction(gridToggleAction_);
  toolBar->addAction(guideToggleAction_);
  addGroup(normalViewAction_, {gridViewAction_, detailViewAction_});
  toolBar->addSeparator();
  updateDisplayMode();
}

void ArtifactToolBar::Impl::updateDisplayMode() {
  // Full mode uses beside-icon labels so the two-row chrome never changes height.
  toolBar->setToolButtonStyle(displayMode_ == ToolBarDisplayMode::Full
                                 ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
  for (auto *action : toolActions_.secondaryActions) {
    if (displayMode_ == ToolBarDisplayMode::Compact)
      toolBar->removeAction(action);
    else if (!toolBar->actions().contains(action))
      toolBar->insertAction(moreActionsButton_, action);
  }
  if (moreActionsButton_)
    moreActionsButton_->setVisible(displayMode_ == ToolBarDisplayMode::Compact);
  styleButtons();
}

void ArtifactToolBar::Impl::setupMoreActionsMenu() {
  if (moreActionsMenu_) {
    delete moreActionsMenu_;
  }
  moreActionsMenu_ = new QMenu(toolBar);

  // Add secondary actions to the menu
  for (auto *action : toolActions_.secondaryActions) {
    moreActionsMenu_->addAction(action);
  }

  // Create "more" button
  moreActionsButton_ = new QAction("...", toolBar);
  moreActionsButton_->setToolTip("More tools");
  toolBar->addAction(moreActionsButton_);
  moreActionsButton_->setStatusTip(QStringLiteral("追加の編集ツールを選択"));
  if (auto *button = toolBar->widgetForAction(moreActionsButton_)) {
    button->setAccessibleName(QStringLiteral("More tools"));
    button->setAccessibleDescription(
        QStringLiteral("Open additional editing tools"));
    button->setMinimumHeight(Artifact::Accessibility::scaledSize(40));
  }
  if (auto *button = qobject_cast<QToolButton *>(toolBar->widgetForAction(moreActionsButton_))) {
    button->setMenu(moreActionsMenu_);
    button->setPopupMode(QToolButton::InstantPopup);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
  }
}

void ArtifactToolBar::Impl::buildToolInfoList() {
  // Already populated during tool creation
  // This method can be used to rebuild if needed
}

void ArtifactToolBar::setDisplayMode(ToolBarDisplayMode mode) {
  if (impl_->displayMode_ == mode) {
    return;
  }
  impl_->displayMode_ = mode;
  impl_->updateDisplayMode();
}

ToolBarDisplayMode ArtifactToolBar::displayMode() const {
  return impl_->displayMode_;
}

float ArtifactToolBar::zoomLevel() const { return impl_->currentZoomLevel_; }

void ArtifactToolBar::setWorkspaceMode(WorkspaceMode mode) {
  if (impl_->workspaceMode_ == mode) {
    return;
  }
  impl_->workspaceMode_ = mode;

  // Update toolbar visibility based on workspace
  switch (mode) {
  case WorkspaceMode::Default:
    setVisible(true);
    break;
  case WorkspaceMode::Import:
    // Emphasize asset and project surfaces.
    break;
  case WorkspaceMode::Layout:
    // Emphasize viewer and inspector surfaces.
    break;
  case WorkspaceMode::Animation:
    // Emphasize timeline-related tools
    break;
  case WorkspaceMode::VFX:
    // Emphasize effect-related tools
    break;
  case WorkspaceMode::Compositing:
    // Emphasize viewer-related tools
    break;
  case WorkspaceMode::Text:
    // Emphasize text and caption editing tools.
    break;
  case WorkspaceMode::Export:
    // Emphasize render/export tools.
    break;
  case WorkspaceMode::Debug:
    // Emphasize diagnostics and inspection tools.
    break;
  case WorkspaceMode::Audio:
    // Minimize visual tools
    break;
  }

  impl_->updateDisplayMode();
  if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
    settings->setProjectDefaultWorkspaceModeText(
        Artifact::workspaceModeText(mode));
  }
  workspaceModeChanged(mode);
}

void ArtifactToolBar::workspaceModeChanged(WorkspaceMode mode) {
  const int modeValue = static_cast<int>(mode);
  const auto publish = [modeValue]() {
    ArtifactCore::globalEventBus().publish<WorkspaceModeChangedEvent>(
        WorkspaceModeChangedEvent{modeValue});
  };
  if (QThread::currentThread() == thread()) {
    publish();
    return;
  }
  QMetaObject::invokeMethod(this, publish, Qt::QueuedConnection);
}

WorkspaceMode ArtifactToolBar::workspaceMode() const {
  return impl_->workspaceMode_;
}

void ArtifactToolBar::setCurrentTool(const QString &toolName) {
  // Find and check the tool action
  for (const auto &info : impl_->toolInfos_) {
    if (info.toolName == toolName) {
      info.action->setChecked(true);
      for (const auto &group : impl_->groupedTools_) {
        if (group.actions.contains(info.action)) {
          // Remember the selected variant without changing group positions.
          group.button->setDefaultAction(info.action);
          group.button->setAccessibleName(info.toolName);
          group.button->setAccessibleDescription(info.action->statusTip());
        }
      }
      if (impl_->currentToolLabel_) {
        impl_->currentToolLabel_->setText(toolName);
        impl_->currentToolLabel_->setToolTip(info.action->statusTip());
        impl_->currentToolIcon_->setPixmap(info.action->icon().pixmap(
            QSize(Accessibility::scaledSize(22), Accessibility::scaledSize(22))));
      }

      // Update tool options bar
      if (impl_->toolOptionsBar_) {
        impl_->toolOptionsBar_->setCurrentTool(toolName);
      }
      break;
    }
  }
}

void ArtifactToolBar::setToolOptionsBar(QWidget *bar) {
  impl_->toolOptionsBar_ = dynamic_cast<ArtifactToolOptionsBar *>(bar);
}

void ArtifactToolBar::refreshFromApplicationState()
{
  if (!impl_) {
    return;
  }

  const int activeToolType = applicationActiveToolTypeForWindow();
  if (activeToolType >= 0) {
    const QString toolLabel =
        toolLabelForType(static_cast<ToolType>(activeToolType));
    if (!toolLabel.isEmpty()) {
      setCurrentTool(toolLabel);
    }
  }
}

void ArtifactToolBar::refreshFromSettings()
{
  if (!impl_) {
    return;
  }

  if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
    const bool showGrid = settings->toolbarShowGrid();
    const bool showGuides = settings->toolbarShowGuide();
    impl_->gridVisible_ = showGrid;
    impl_->guideVisible_ = showGuides;

    if (impl_->gridToggleAction_) {
      const QSignalBlocker blocker(impl_->gridToggleAction_);
      impl_->gridToggleAction_->setChecked(showGrid);
      impl_->gridToggleAction_->setIcon(loadIconWithFallback(
          showGrid ? QString::fromLatin1(kToolbarIconGridOn)
                   : QString::fromLatin1(kToolbarIconGridOff)));
    }
    if (impl_->guideToggleAction_) {
      const QSignalBlocker blocker(impl_->guideToggleAction_);
      impl_->guideToggleAction_->setChecked(showGuides);
      impl_->guideToggleAction_->setIcon(loadIconWithFallback(
          showGuides ? QString::fromLatin1(kToolbarIconGuidesOn)
                     : QString::fromLatin1(kToolbarIconGuidesOff)));
    }
  }
}

} // namespace Artifact

extern "C++" QToolBar* Artifact::applicationCreateToolBarForWindow(
    QWidget* parent) {
  return new ArtifactToolBar(parent);
}

extern "C++" void Artifact::applicationToolBarSetOptionsBarForWindow(
    QToolBar* toolBar, QWidget* toolOptionsBar) {
  auto* bar = dynamic_cast<ArtifactToolBar*>(toolBar);
  if (bar) {
    bar->setToolOptionsBar(toolOptionsBar);
  }
}

extern "C++" void Artifact::applicationToolBarRefreshApplicationStateForWindow(
    QToolBar* toolBar) {
  if (auto* bar = dynamic_cast<ArtifactToolBar*>(toolBar)) {
    bar->refreshFromApplicationState();
  }
}

extern "C++" void Artifact::applicationToolBarRefreshSettingsForWindow(
    QToolBar* toolBar) {
  if (auto* bar = dynamic_cast<ArtifactToolBar*>(toolBar)) {
    bar->refreshFromSettings();
  }
}

extern "C++" void Artifact::applicationToolBarSetWorkspaceModeForWindow(
    QToolBar* toolBar, int mode) {
  if (auto* bar = dynamic_cast<ArtifactToolBar*>(toolBar)) {
    bar->setWorkspaceMode(static_cast<WorkspaceMode>(mode));
  }
}

extern "C++" int Artifact::applicationToolBarWorkspaceModeForWindow(
    QToolBar* toolBar) {
  if (auto* bar = dynamic_cast<ArtifactToolBar*>(toolBar)) {
    return static_cast<int>(bar->workspaceMode());
  }
  return -1;
}
