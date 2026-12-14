module;
#include "../../../include/Widgets/Render/ArtifactCompositionFocusReview.hpp"
#include <QAction>
#include <QActionGroup>
#include <QAccessible>
#include <QClipboard>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColor>
#include <QComboBox>
#include <QDialog>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QCursor>
#include <QDebug>
#include <QLoggingCategory>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QEvent>
#include <QFrame>
#include <QFileInfo>
#include <QFocusEvent>
#include <QFontMetrics>
#include <QFont>
#include <QPalette>
#include <QPen>
#include <QRectF>
#include <QSizePolicy>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QHideEvent>
#include <QIcon>
#include <QInputDialog>
#include <QInputMethodEvent>
#include <QImageReader>
#include <QKeySequence>
#include <QLayout>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTabletEvent>
#include <QPointer>
#include <QPolygonF>
#include <QQuaternion>
#include <QMessageBox>
#include <QResizeEvent>
#include <QRegion>
#include <QSet>
#include <QLineEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSize>
#include <QSpinBox>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QStringList>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QTransform>
#include <QVBoxLayout>
#include <QVariant>
#include <QLabel>
#include <QLocale>
#include <QVector>
#include <QPair>
#include <QVector3D>
#include <QWheelEvent>
#include <QFileDialog>
#include <QProgressDialog>
#include <QProgressBar>
#include <QFile>
#include <QApplication>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QWidget>
#include <QWidgetAction>
#include <QSlider>
#include <QtSVG/QSvgRenderer>
#include <algorithm>
#include <optional>
#include <cmath>
#include <limits>
#include <array>
#include <atomic>
#include <deque>
#include <functional>
#include <chrono>
#include <thread>
#include <utility>
#include <wobjectimpl.h>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#endif

module Artifact.Widgets.CompositionEditor;
import Memory.SharedPtr;

import Artifact.Widgets.CompositionRenderController;
import Math.Vec;
import Artifact.Widgets.CompositionEmptyOverlay;
import Artifact.Widgets.CompositionTextEditor;
import Artifact.Widgets.CompositionCleanup;
import Artifact.Widgets.ViewOrientationWidget;
import Artifact.Widgets.PointTrackerGizmo;
import Translation.Manager;
import Artifact.Service.Application;
import Tool;
import Artifact.Contents.Viewer;
import Artifact.Widgets.TransformGizmo;
import Artifact.Widgets.Gizmo3D;
import Artifact.Widgets.PieMenu;
import Input.Operator;
import UI.ShortcutBindings;
import UI.View.Orientation.Navigator;
import Math.Interpolate;
import Color.Float;
import Artifact.Render.Config;
import Artifact.Composition.Abstract;
import Artifact.Layer.Abstract;
import Artifact.Layer.Factory;
import Artifact.Layers.Abstract._2D;
import Artifact.Layer.Paint;
import Artifact.Render.Queue.Service;
import Artifact.Layer.Shape;
import Artifact.Layer.Text;
import Artifact.Layer.Svg;
import Artifact.Layer.Image;
import Artifact.Layer.Composition;
import Artifact.Project.Items;
import NLE.Core;
import NLE.OTIO;
import Artifact.Layers.SolidImage;
import Artifact.Layers.Noise;
import Artifact.Application.Manager;
import Artifact.Layers.Selection.Manager;
import Artifact.Tool.Brush;
import Artifact.Tool.MotionSketchTool;
import Artifact.Service.ActiveContext;
import Artifact.Service.Project;
import Artifact.Service.Effect;
import Artifact.Effect.Abstract;
import Property.Abstract;
import Artifact.Template.Document;
import Artifact.Service.Playback;

import Artifact.Audio.ScrubController;
import Artifact.Application.ProjectBundleIpc;
import Time.Rational;
import Artifact.Layer.Video;
import Artifact.Layer.Clone;
import Artifact.Layer.Camera;
import Artifact.Layer.Light;
import Artifact.Layer.EnvironmentMapInitParams;
import Artifact.Layer.ParametricComposition;
import Artifact.Tool.Manager;
import Artifact.Tool.PuppetTool;
import FloatColorPickerDialog;
import Artifact.Widgets.Dialog.FloatColorPickerHooks;
import Artifact.Widgets.CreateCameraLayerDialog;
import Artifact.Widgets.CreateLightLayerDialog;
import Artifact.Widgets.CreateNoiseLayerDialog;
import Clipboard.ClipboardManager;
import Utils.Path;
import Utils.String.UniString;
import Artifact.Layer.InitParams;
import File.TypeDetector;
import Application.AppSettings;
import Settings.Accessibility;
import Widgets.Utils.CSS;
import Event.Bus;
import Artifact.Event.Layer.Selection.Types;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Playback.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Event.Project.Composition.Types;
import Math.Interpolate;
import Artifact.Event.Workspace.Types;
import Artifact.Widgets.ProfilerOverlay;
import Artifact.Widgets.ProfilerPanel;
import Artifact.Widgets.EventBusDebugger;
import Artifact.Widget.Dialog.ScreenshotExport;
import Dialog.Composition;
import ArtifactCore.Utils.PerformanceProfiler;
import Image.ImageF32x4_RGBA;
import Artifact.Render.IRenderer;
import IO.ImageExporter;
import Image.ExportOptions;
import VectorScopeWidget;
import WaveformScopeWidget;
import ParadeScopeWidget;
import HistgramWidget;
import Codec.Thumbnail.FFmpeg;
import UI.ShortcutBindings;
import Undo.UndoManager;
import Configuration.LayeredConfigStore;
import Configuration.ConfigLayer;
import Frame.Position;
import Utils.Id;
import Frame.Range;
import ImageProcessing.ProceduralTexture;
import Artifact.Layers.FixedGeometry3D;
import Artifact.Composition.InitParams;
import Core.ArtifactString;

namespace Artifact {

W_OBJECT_IMPL(ArtifactCompositionEditor)
Q_LOGGING_CATEGORY(compositionViewLog, "artifact.compositionview");

namespace {
class ViewportStateMenu final : public QMenu {
public:
  using HideHandler = std::function<void()>;

  explicit ViewportStateMenu(QWidget *parent = nullptr) : QMenu(parent) {}
  explicit ViewportStateMenu(const QString &title, QWidget *parent = nullptr)
      : QMenu(title, parent) {}

  void setHideHandler(HideHandler handler) {
    hideHandler_ = std::move(handler);
  }

protected:
  void hideEvent(QHideEvent *event) override {
    QMenu::hideEvent(event);
    if (hideHandler_) {
      hideHandler_();
    }
  }

private:
  HideHandler hideHandler_;
};

QString trackerPanelText(const QString& key, const QString& fallback) {
  return TranslationManager::instance().tr(
      QStringLiteral("tracker.panel.") + key, fallback);
}

class TrackerConfidenceChart final : public QWidget {
public:
  static constexpr int SampleCapacity = 48;

  explicit TrackerConfidenceChart(QWidget* parent = nullptr) : QWidget(parent) {
    setMinimumHeight(52);
    setMinimumWidth(112);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAccessibleName(trackerPanelText(QStringLiteral("quality.chart_name"),
                                       QStringLiteral("Tracking confidence")));
  }

  void setSamples(const float* values, const float* timeFractions,
                  const bool* breakBefore, int count, double threshold) {
    const int boundedCount = values
                                 ? std::clamp(count, 0, SampleCapacity)
                                 : 0;
    const float boundedThreshold = std::isfinite(threshold)
                                       ? static_cast<float>(std::clamp(threshold, 0.0, 1.0))
                                       : 0.5f;
    bool changed = boundedCount != count_ || boundedThreshold != threshold_;
    threshold_ = boundedThreshold;
    for (int i = 0; i < boundedCount; ++i) {
      const auto index = static_cast<std::size_t>(i);
      const float time = timeFractions ? timeFractions[i] :
                         (boundedCount > 1 ? static_cast<float>(i) / (boundedCount - 1)
                                           : 0.5f);
      const bool gap = breakBefore && breakBefore[i];
      if (samples_[index] != values[i] || times_[index] != time ||
          breakBefore_[index] != gap) {
        changed = true;
      }
      samples_[index] = values[i];
      times_[index] = time;
      breakBefore_[index] = gap;
    }
    if (count_ > boundedCount) changed = true;
    count_ = boundedCount;
    if (changed) update();
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF plot = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);
    painter.fillRect(plot, palette().color(QPalette::Base));
    painter.setPen(QPen(palette().color(QPalette::Mid), 1.0));
    painter.drawRect(plot);
    const QRectF graph = plot.adjusted(4.0, 4.0, -4.0, -4.0);
    painter.setPen(QPen(palette().color(QPalette::Mid), 0.7));
    for (int row = 1; row < 4; ++row) {
      const qreal y = graph.top() + graph.height() * row / 4.0;
      painter.drawLine(QPointF(graph.left(), y), QPointF(graph.right(), y));
    }
    if (count_ <= 0 || graph.width() <= 0.0 || graph.height() <= 0.0) return;
    const qreal thresholdY = graph.bottom() - threshold_ * graph.height();
    painter.setPen(QPen(palette().color(QPalette::Link), 1.0, Qt::DashLine));
    painter.drawLine(QPointF(graph.left(), thresholdY),
                     QPointF(graph.right(), thresholdY));
    painter.setPen(QPen(palette().color(QPalette::Highlight), 1.6,
                        Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPointF previous;
    for (int i = 0; i < count_; ++i) {
      const qreal x = graph.left() + graph.width() *
                          std::clamp(static_cast<qreal>(times_[static_cast<std::size_t>(i)]),
                                     0.0, 1.0);
      const qreal confidence = std::clamp(
          static_cast<qreal>(samples_[static_cast<std::size_t>(i)]), 0.0, 1.0);
      const QPointF point(x, graph.bottom() - confidence * graph.height());
      if (i == 0 || breakBefore_[static_cast<std::size_t>(i)]) {
        painter.drawPoint(point);
      } else {
        painter.drawLine(previous, point);
      }
      previous = point;
    }
  }

private:
  std::array<float, SampleCapacity> samples_{};
  std::array<float, SampleCapacity> times_{};
  std::array<bool, SampleCapacity> breakBefore_{};
  int count_ = 0;
  float threshold_ = 0.5f;
};

void updateAccessibleState(QWidget* widget, const QString& description) {
  if (!widget || widget->accessibleDescription() == description) {
    return;
  }
  widget->setAccessibleDescription(description);
  if (QAccessible::isActive()) {
    QAccessibleEvent event(widget, QAccessible::DescriptionChanged);
    QAccessible::updateAccessibility(&event);
  }
}

double safeCompositionFrameRate(const ArtifactAbstractComposition *composition)
{
  if (!composition) {
    return 30.0;
  }
  const double rawFps = composition->frameRate().framerate();
  if (!std::isfinite(rawFps) || rawFps <= 0.0) {
    return 30.0;
  }
  return std::clamp(rawFps, 1.0, 10000.0);
}

double safeCompositionFrameRate(const ArtifactCompositionPtr& composition)
{
  return safeCompositionFrameRate(composition.get());
}

bool commitAnimationLayerSnapshot(const ArtifactAbstractLayerPtr& layer,
                                  const QJsonObject& before,
                                  const QJsonObject& after)
{
  if (!layer) {
    return false;
  }
  if (auto* manager = UndoManager::instance()) {
    const bool accepted = manager->push(
        std::make_unique<AnimationLayerStackSnapshotCommand>(
            layer, before, after));
    if (!accepted) {
      layer->restoreAnimationLayersSnapshot(before);
      layer->changed();
    }
    return accepted;
  }

  layer->restoreAnimationLayersSnapshot(after);
  layer->changed();
  return layer->animationLayersSnapshot() == after;
}

int compositionFrameRateScale(const ArtifactAbstractComposition *composition)
{
  return std::max(1, static_cast<int>(std::llround(
      safeCompositionFrameRate(composition))));
}

int compositionFrameRateScale(const ArtifactCompositionPtr& composition)
{
  return compositionFrameRateScale(composition.get());
}

QDockWidget* findDockByTitle(QWidget* window, const QString& title)
{
  if (!window) {
    return nullptr;
  }
  const auto docks = window->findChildren<QDockWidget*>();
  for (QDockWidget* dock : docks) {
    if (dock && dock->windowTitle() == title) {
      return dock;
    }
  }
  return nullptr;
}

void activateDock(QWidget* window, const QString& title)
{
  auto* dock = findDockByTitle(window, title);
  if (!dock) {
    return;
  }
  dock->setVisible(true);
  dock->raise();
  dock->activateWindow();
}

void openContentsViewerCompareSurfaceImpl()
{
  ArtifactContentsViewer *viewer = nullptr;
  for (QWidget *widget : QApplication::allWidgets()) {
    viewer = qobject_cast<ArtifactContentsViewer *>(widget);
    if (viewer) {
      break;
    }
  }
  if (!viewer) {
    return;
  }

  for (QWidget *widget : QApplication::topLevelWidgets()) {
    if (auto *mainWindow = qobject_cast<QWidget *>(widget)) {
      activateDock(mainWindow, QStringLiteral("Contents Viewer"));
      break;
    }
  }

  viewer->setViewerMode(ContentsViewerMode::Compare);
  viewer->raise();
  viewer->activateWindow();
  viewer->setFocus(Qt::OtherFocusReason);
}

QCursor makeMaskAddCursor()
{
  static const QCursor cursor = []() {
    QPixmap pixmap(24, 24);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QColor darkLine(0, 0, 0, 220);
    const QColor lightLine(255, 255, 255, 245);
    QPen pen(darkLine, 1.8);
    pen.setCapStyle(Qt::SquareCap);
    painter.setPen(pen);
    painter.drawLine(12, 2, 12, 22);
    painter.drawLine(2, 12, 22, 12);

    pen.setColor(lightLine);
    pen.setWidthF(1.0);
    painter.setPen(pen);
    painter.drawLine(12, 4, 12, 20);
    painter.drawLine(4, 12, 20, 12);

    pen.setColor(QColor(255, 255, 255, 255));
    pen.setWidthF(1.6);
    painter.setPen(pen);
    painter.drawLine(9, 12, 15, 12);
    painter.drawLine(12, 9, 12, 15);

    painter.end();
    return QCursor(pixmap, 12, 12);
  }();
  return cursor;
}

void polishEditorMenu(QMenu* menu, QWidget* owner)
{
  if (!menu) {
    return;
  }

  const auto& theme = ArtifactCore::currentDCCTheme();
  QPalette pal = menu->palette();
  pal.setColor(QPalette::Window, QColor(theme.secondaryBackgroundColor));
  pal.setColor(QPalette::Base, QColor(theme.secondaryBackgroundColor));
  pal.setColor(QPalette::Button, QColor(theme.secondaryBackgroundColor));
  pal.setColor(QPalette::Text, QColor(theme.textColor));
  pal.setColor(QPalette::WindowText, QColor(theme.textColor));
  pal.setColor(QPalette::ButtonText, QColor(theme.textColor));
  pal.setColor(QPalette::Highlight, QColor(theme.accentColor));
  pal.setColor(QPalette::HighlightedText, QColor(theme.backgroundColor));
  menu->setPalette(pal);

  QFont font = owner ? owner->font() : menu->font();
  if (font.pointSize() < 11) {
    font.setPointSize(11);
  }
  menu->setFont(font);
}

// CompositionEditor 内部の同期は Qt signal を増やさず、
// ここで定義する deferred event に集約する。
// selection / tool label / fit などの状態変化は postEvent でまとめて反映する。
class CompositionEditorDeferredEvent final : public QEvent {
public:
  enum class Kind {
    SelectionSync,
    ToolLabelSync,
    DirtyStateSync,
  };

  static QEvent::Type eventType() {
    static const int typeId = QEvent::registerEventType();
    return static_cast<QEvent::Type>(typeId);
  }

  explicit CompositionEditorDeferredEvent(Kind kind)
      : QEvent(eventType()), kind(kind) {}

  Kind kind;
};

class CompositionChromeTabLabel final : public QLabel {
public:
  explicit CompositionChromeTabLabel(QWidget *parent = nullptr)
      : QLabel(parent) {}

  void setContextMenuHandler(std::function<void(const QPoint &)> handler) {
    contextMenuHandler_ = std::move(handler);
  }

protected:
  void contextMenuEvent(QContextMenuEvent *event) override {
    if (!event || !contextMenuHandler_) {
      QLabel::contextMenuEvent(event);
      return;
    }
    contextMenuHandler_(event->globalPos());
    event->accept();
  }

private:
  std::function<void(const QPoint &)> contextMenuHandler_;
};

QAction *findApplicationAction(const QKeySequence &shortcut)
{
  for (QWidget *topLevel : QApplication::topLevelWidgets()) {
    if (!topLevel) continue;
    for (QAction *action : topLevel->findChildren<QAction *>()) {
      if (action && action->isEnabled() && action->shortcut() == shortcut) {
        return action;
      }
    }
  }
  return nullptr;
}

QIcon loadIconWithFallback(const QString &fileName) {
  const QString resourcePath = ArtifactCore::resolveIconResourcePath(fileName);
  QIcon icon(resourcePath);
  if (!icon.isNull()) {
    return icon;
  }
  return QIcon(ArtifactCore::resolveIconPath(fileName));
}

QIcon loadEditorMenuIcon(const QString &fileName) {
  return loadIconWithFallback(fileName);
}

QImage selectedLayerDebugImage(const ArtifactAbstractLayerPtr& layer) {
  if (!layer) {
    return {};
  }

  if (const auto video = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
    return video->currentFrameToQImage();
  }
  if (const auto text = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer)) {
    return text->toQImage();
  }
  if (const auto image = ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer)) {
    return image->toQImage();
  }
  if (const auto solidImage =
          ArtifactCore::dynamicPointerCast<ArtifactSolidImageLayer>(layer)) {
    return solidImage->toQImage();
  }
  if (const auto svg = ArtifactCore::dynamicPointerCast<ArtifactSvgLayer>(layer)) {
    return svg->toQImage();
  }
  if (const auto shape = ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(layer)) {
    return shape->toQImage();
  }
  if (const auto clone = ArtifactCore::dynamicPointerCast<ArtifactCloneLayer>(layer)) {
    return clone->toQImage();
  }
  return {};
}

QString screenshotDefaultExtensionForFilter(const QString& selectedFilter)
{
  // フィルタのパターンを能力表と突き合わせ、選択された形式の拡張子を返す。
  const QString patterns = ArtifactCore::FileTypeDetector::suffixPatterns(
      ArtifactCore::FileCapability::ImageExport);
  for (const QString& pattern : patterns.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
    if (selectedFilter.contains(pattern, Qt::CaseInsensitive)) {
      return pattern.mid(2);
    }
  }
  return QStringLiteral("png");
}

QString screenshotImageFilter()
{
  const QString patterns = ArtifactCore::FileTypeDetector::suffixPatterns(
      ArtifactCore::FileCapability::ImageExport);
  QStringList filters;
  for (const QString& pattern : patterns.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
    const QString extension = pattern.mid(2);
    filters.append(QStringLiteral("%1 Image (*.%2)")
                       .arg(extension.toUpper(), extension));
  }
  filters.append(QStringLiteral("All Files (*.*)"));
  return filters.join(QStringLiteral(";;"));
}

QString ensureScreenshotSuffix(QString path, const QString& selectedFilter)
{
  if (path.isEmpty()) {
    return path;
  }
  if (QFileInfo(path).suffix().isEmpty()) {
    path += QStringLiteral(".");
    path += screenshotDefaultExtensionForFilter(selectedFilter);
  }
  return path;
}

QImage captureCompositionScreenshot(CompositionRenderController* controller, QWidget* fallbackWidget)
{
  const auto hasVisiblePixels = [](const QImage& image) {
    if (image.isNull()) return false;
    const int stepX = std::max(1, image.width() / 8);
    const int stepY = std::max(1, image.height() / 8);
    for (int y = 0; y < image.height(); y += stepY) {
      for (int x = 0; x < image.width(); x += stepX) {
        const QColor pixel = image.pixelColor(x, y);
        if (pixel.red() != 0 || pixel.green() != 0 || pixel.blue() != 0 || pixel.alpha() != 255) {
          return true;
        }
      }
    }
    return false;
  };
  if (controller) {
    const QImage frame = controller->captureCurrentFrameImage();
    if (hasVisiblePixels(frame)) {
      return frame;
    }
  }

  if (fallbackWidget) {
    const QImage grabbed = fallbackWidget->grab().toImage();
    if (hasVisiblePixels(grabbed)) {
      return grabbed;
    }
  }

  return QImage();
}

QImage captureScreenshotForOptions(CompositionRenderController* controller,
                                   QWidget* fallbackWidget,
                                   ScreenshotCaptureSource source)
{
  if (source == ScreenshotCaptureSource::WholeWindow && fallbackWidget) {
    return fallbackWidget->grab().toImage();
  }
  return captureCompositionScreenshot(controller, fallbackWidget);
}

bool saveScreenshotImage(const QImage& image, const QString& filePath, const QString& format, int jpegQuality)
{
  if (image.isNull() || filePath.isEmpty()) {
    return false;
  }

  ArtifactCore::ImageExportOptions options;
  options.format = format.toLower();
  options.compressionQuality = static_cast<float>(jpegQuality);
  // EXR は自動で FLOAT に昇格される (ImageExporter 内の resolveWriteType による)

  ArtifactCore::ImageExporter exporter;
  auto result = exporter.write(image, filePath, options);
  if (!result.success) {
    qWarning() << "saveScreenshotImage failed:" << result.errorStage << result.errorMessage;
  }
  return result.success;
}

QString shapeTypeDisplayName(ShapeType type) {
  switch (type) {
  case ShapeType::Rect:
    return QStringLiteral("Rect");
  case ShapeType::Ellipse:
    return QStringLiteral("Ellipse");
  case ShapeType::Star:
    return QStringLiteral("Star");
  case ShapeType::Polygon:
    return QStringLiteral("Polygon");
  case ShapeType::Line:
    return QStringLiteral("Line");
  case ShapeType::Triangle:
    return QStringLiteral("Triangle");
  case ShapeType::Square:
    return QStringLiteral("Square");
  case ShapeType::Arrow:
    return QStringLiteral("Arrow");
  case ShapeType::Heart:
    return QStringLiteral("Heart");
  case ShapeType::Diamond:
    return QStringLiteral("Diamond");
  case ShapeType::Gear:
    return QStringLiteral("Gear");
  case ShapeType::Cross:
    return QStringLiteral("Cross");
  }
  return QStringLiteral("Shape");
}

QString shapeSelectionDetail(const ArtifactCore::SharedPtr<ArtifactShapeLayer> &shape) {
  if (!shape) {
    return {};
  }

  QString detail = QStringLiteral("Shape - %1 - %2x%3")
                       .arg(shapeTypeDisplayName(shape->shapeType()))
                       .arg(shape->shapeWidth())
                       .arg(shape->shapeHeight());

  const auto type = shape->shapeType();
  if (type == ShapeType::Polygon) {
    const int pointCount = static_cast<int>(shape->customPolygonPoints().size());
    if (pointCount > 0) {
      detail += QStringLiteral(" - polygon (%1 pts)").arg(pointCount);
      detail += shape->customPolygonClosed()
                    ? QStringLiteral(", closed")
                    : QStringLiteral(", open");
    }
  } else if (shape->hasCustomPath()) {
    const auto verts = shape->customPathVertices();
    int smoothCount = 0;
    int tangentCount = 0;
    for (const auto& v : verts) {
      if (v.smooth) {
        ++smoothCount;
      }
      if (v.inTangent != QPointF(0, 0) || v.outTangent != QPointF(0, 0)) {
        ++tangentCount;
      }
    }
    detail += QStringLiteral(" - editable path (%1 verts, %2 smooth, %3 tangents)")
                  .arg(static_cast<int>(verts.size()))
                  .arg(smoothCount)
                  .arg(tangentCount);
    detail += shape->customPathClosed()
                  ? QStringLiteral(" - closed")
                  : QStringLiteral(" - open");
  } else if (type == ShapeType::Star) {
    detail += QStringLiteral(" - %1 spikes").arg(shape->starPoints());
  } else if (type == ShapeType::Rect || type == ShapeType::Square) {
    const float radius = shape->cornerRadius();
    if (radius > 0.0f) {
      detail += QStringLiteral(" - r%1").arg(radius, 0, 'f', 1);
    }
  }

  if (shape->shapeOperatorCount() > 0) {
    detail += QStringLiteral(" - %1 ops").arg(shape->shapeOperatorCount());
  }

  if (type != ShapeType::Line) {
    detail += QStringLiteral(" - vertex/segment edit ready");
  }
  return detail;
}

ArtifactCompositionPtr resolvePreferredComposition() {
  // A project with no current composition is authoritative.  ActiveContext and
  // PlaybackService can retain a composition from the previous project during
  // a project transition, but that stale pointer must not turn the empty
  // viewport state into the "no layers" state.
  ArtifactCompositionPtr projectComposition;
  if (auto *service = ArtifactProjectService::instance()) {
    projectComposition = service->currentComposition().lock();
    if (!projectComposition) {
      return {};
    }
  }

  if (auto *active = ArtifactActiveContextService::instance()) {
    if (auto comp = active->activeComposition()) {
      return comp;
    }
  }

  if (auto *playback = ArtifactPlaybackService::instance()) {
    if (auto comp = playback->currentComposition()) {
      return comp;
    }
  }

  return projectComposition;
}

bool isSvgShapeFile(const QString &path) {
  return QFileInfo(path).suffix().compare(QStringLiteral("svg"),
                                          Qt::CaseInsensitive) == 0;
}

QString resolveImportedAssetPathForSource(const QString &sourcePath,
                                          const QStringList &importedPaths) {
  if (sourcePath.isEmpty() || importedPaths.isEmpty()) {
    return sourcePath;
  }

  const QString sourceFileName = QFileInfo(sourcePath).fileName();
  for (const QString &importedPath : importedPaths) {
    if (QFileInfo(importedPath)
            .fileName()
            .compare(sourceFileName, Qt::CaseInsensitive) == 0) {
      return importedPath;
    }
  }

  if (importedPaths.size() == 1) {
    return importedPaths.first();
  }

  return sourcePath;
}

struct PendingDroppedAsset {
  QString originalPath;
  QString importedPath;
  QString layerName;
  ArtifactCore::FileType fileType = ArtifactCore::FileType::Unknown;
  bool svgShapeFile = false;
  QPointF dropViewportPos;
  bool hasDropViewportPos = false;
  // Image replacement keeps the current transform by default. Holding Shift
  // at drop time opts into a fresh, centered placement for the new source.
  Qt::KeyboardModifiers dropModifiers = Qt::NoModifier;
};

// Single-image drop onto an image layer replaces its source in place. The
// default keeps the transform; Shift requests a fresh centered placement.
class ImageSourceReplaceCommand final : public UndoCommand {
 public:
  ImageSourceReplaceCommand(ArtifactAbstractLayerPtr layer, QString beforePath,
                            QString afterPath,
                            bool resetPlacement = false)
      : layer_(std::move(layer)),
        beforePath_(std::move(beforePath)),
        afterPath_(std::move(afterPath)),
        resetPlacement_(resetPlacement) {
    if (layer_ && resetPlacement_) {
      const auto time = ArtifactCore::RationalTime(layer_->currentFrame(), 30);
      const auto snapshot = layer_->transform3D().snapshotAt(time);
      beforeTransform_.position =
          QVector3D(snapshot.positionX, snapshot.positionY, snapshot.positionZ);
      beforeTransform_.scale =
          QVector3D(snapshot.scaleX, snapshot.scaleY, snapshot.scaleZ);
      beforeTransform_.anchor =
          QVector3D(snapshot.anchorX, snapshot.anchorY, snapshot.anchorZ);
      beforeTransform_.rotation = snapshot.rotation;
      beforeTransformCaptured_ = true;
    }
  }

  void undo() override {
    lastOperationSucceeded_ = apply(beforePath_, false);
    if (lastOperationSucceeded_ && resetPlacement_ && beforeTransformCaptured_) {
      restoreBeforeTransform();
    }
  }
  void redo() override { lastOperationSucceeded_ = apply(afterPath_, resetPlacement_); }
  bool lastOperationSucceeded() const override {
    return lastOperationSucceeded_;
  }
  QString label() const override {
    return QStringLiteral("Replace Image Source");
  }

 private:
  bool apply(const QString& path, bool resetPlacement) {
    if (!layer_ || path.isEmpty()) {
      return false;
    }
    const auto imageLayer =
        ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer_);
    if (!imageLayer) {
      return false;
    }
    const bool loaded = imageLayer->loadFromPath(path);
    if (!loaded) {
      return false;
    }
    if (resetPlacement) {
      const auto time = ArtifactCore::RationalTime(layer_->currentFrame(), 30);
      const auto sourceBounds = layer_->localBounds();
      const QPointF anchor = sourceBounds.isValid() ? sourceBounds.center()
                                                     : QPointF(0.0, 0.0);
      QSize compSize;
      if (auto *comp = static_cast<ArtifactAbstractComposition *>(
              layer_->composition())) {
        compSize = comp->settings().compositionSize();
      }
      const float compW = static_cast<float>(compSize.width() > 0
                                                 ? compSize.width()
                                                 : 1920);
      const float compH = static_cast<float>(compSize.height() > 0
                                                 ? compSize.height()
                                                 : 1080);
      auto &transform = layer_->transform3D();
      transform.setAnchor(time, static_cast<float>(anchor.x()),
                          static_cast<float>(anchor.y()), 0.0f);
      transform.setPosition(time, compW * 0.5f, compH * 0.5f);
      transform.setScale(time, 1.0f, 1.0f, 1.0f);
      transform.setRotation(time, 0.0f);
      layer_->setDirty(LayerDirtyFlag::Transform);
    }
    layer_->changed();
    if (auto* manager = UndoManager::instance()) {
      manager->notifyAnythingChanged();
    }
    return true;
  }

  void restoreBeforeTransform() {
    if (!layer_) return;
    const auto time = ArtifactCore::RationalTime(layer_->currentFrame(), 30);
    auto &transform = layer_->transform3D();
    transform.setAnchor(time, beforeTransform_.anchor.x(),
                        beforeTransform_.anchor.y(), beforeTransform_.anchor.z());
    transform.setPosition(time, beforeTransform_.position.x(),
                          beforeTransform_.position.y());
    transform.setPositionZ(time, beforeTransform_.position.z());
    transform.setScale(time, beforeTransform_.scale.x(), beforeTransform_.scale.y(),
                       beforeTransform_.scale.z());
    transform.setRotation(time, beforeTransform_.rotation);
    layer_->setDirty(LayerDirtyFlag::Transform);
    layer_->changed();
  }

  struct TransformState {
    QVector3D position;
    QVector3D scale{1.0f, 1.0f, 1.0f};
    QVector3D anchor;
    float rotation = 0.0f;
  };

  ArtifactAbstractLayerPtr layer_;
  QString beforePath_;
  QString afterPath_;
  bool resetPlacement_ = false;
  bool beforeTransformCaptured_ = false;
  TransformState beforeTransform_;
  bool lastOperationSucceeded_ = true;
};

// Invisible input surface for the in-viewport text editing session. The
// widget owns keyboard focus and IME handling while the caret / selection /
// preedit visuals are drawn by the render controller's overlay path.
class TextEditCaretOverlay final : public QPlainTextEdit {
public:
  TextEditCaretOverlay(CompositionRenderController *controller,
                       QWidget *parent)
      : QPlainTextEdit(parent), controller_(controller) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFrameShape(QFrame::NoFrame);
    document()->setDocumentMargin(0.0);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    QPalette invisiblePalette = palette();
    invisiblePalette.setColor(QPalette::Base, QColor(0, 0, 0, 0));
    invisiblePalette.setColor(QPalette::Text, QColor(0, 0, 0, 0));
    invisiblePalette.setColor(QPalette::Highlight, QColor(0, 0, 0, 0));
    invisiblePalette.setColor(QPalette::HighlightedText, QColor(0, 0, 0, 0));
    invisiblePalette.setColor(QPalette::Window, QColor(0, 0, 0, 0));
    setPalette(invisiblePalette);
    viewport()->setAutoFillBackground(false);
    setFocusPolicy(Qt::StrongFocus);
  }

  void keyPressEvent(QKeyEvent *event) override {
    if (event->key() == Qt::Key_Escape) {
      if (finishRequested) {
        finishRequested(true);
      }
      event->accept();
      return;
    }
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        event->modifiers().testFlag(Qt::ControlModifier)) {
      if (finishRequested) {
        finishRequested(false);
      }
      event->accept();
      return;
    }
    QPlainTextEdit::keyPressEvent(event);
    syncToController();
  }

  void inputMethodEvent(QInputMethodEvent *event) override {
    QPlainTextEdit::inputMethodEvent(event);
    syncToController(event->preeditString());
  }

  void focusOutEvent(QFocusEvent *event) override {
    QPlainTextEdit::focusOutEvent(event);
    if (finishRequested) {
      finishRequested(false);
    }
  }

  void syncToController(const QString &preeditText = QString()) {
    if (controller_ && controller_->isTextEditSessionActive()) {
      controller_->textSessionSyncFromEditor(
          toPlainText(), textCursor().position(), textCursor().anchor(),
          preeditText);
    }
  }

  void placeCaretAt(int utf16Pos, bool extendSelection) {
    const QString currentText = toPlainText();
    QTextCursor cursor = textCursor();
    cursor.setPosition(std::clamp(utf16Pos, 0, static_cast<int>(currentText.length())),
                       extendSelection ? QTextCursor::KeepAnchor
                                       : QTextCursor::MoveAnchor);
    setTextCursor(cursor);
    syncToController();
  }

  void selectAllText() {
    QTextCursor cursor = textCursor();
    cursor.movePosition(QTextCursor::End, QTextCursor::MoveAnchor);
    cursor.movePosition(QTextCursor::Start, QTextCursor::KeepAnchor);
    setTextCursor(cursor);
  }

  std::function<void(bool)> finishRequested;

private:
  CompositionRenderController *controller_ = nullptr;
};

class CompositionViewport final : public QWidget {
  friend class CompositionOverlayWidget;

public:
  enum class NavigationFeedbackMode {
    None,
    Orbit,
    Pan,
    Zoom,
  };

  struct NavigationSessionState {
    bool panning = false;
    bool orbiting = false;
    bool zooming = false;
  };

  NavigationSessionState navigationSessionState() const {
    return {isPanning_, isAltOrbiting_, isAltZooming_};
  }

  void restoreNavigationSessionState(const NavigationSessionState &state) {
    isPanning_ = state.panning;
    isAltOrbiting_ = state.orbiting;
    isAltZooming_ = state.zooming;
  }

  explicit CompositionViewport(CompositionRenderController *controller,
                               QWidget *parent = nullptr)
      : QWidget(parent), controller_(controller) {
    setMinimumSize(1, 1);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setMouseTracking(true);
    setAttribute(Qt::WA_TabletTracking, true);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(QStringLiteral("Composition Editor"));
    setAccessibleDescription(QStringLiteral("Edit and preview the active composition"));
    setAcceptDrops(true); // アセットブラウザからのD&Dを受け付ける

    resizeDebounceTimer_ = new QTimer(this);
    resizeDebounceTimer_->setSingleShot(true);
    QObject::connect(resizeDebounceTimer_, &QTimer::timeout, this, [this]() {
      if (!controller_ || !controller_->isInitialized()) {
        resizePending_ = false;
        return;
      }
      const QSize pendingSize =
          pendingResizeSize_.isValid() ? pendingResizeSize_ : size();
      controller_->setViewportSize(
          ArtifactCore::Coordinates::screenLogicalExtent(
              static_cast<float>(pendingSize.width()),
              static_cast<float>(pendingSize.height())));
      controller_->recreateSwapChain(this);
      controller_->markRenderDirty();
      resizePending_ = false;
      if (pendingInitialFit_) {
        QTimer::singleShot(50, this, [this]() { scheduleInitialFit(); });
      }
    });

    readinessTimer_ = new QTimer(this);
    readinessTimer_->setSingleShot(true);
    QObject::connect(readinessTimer_, &QTimer::timeout, this, [this]() {
      readinessScheduled_ = false;
      ensureViewportReady(pendingReadinessReason_.isEmpty()
                              ? QStringLiteral("timer")
                              : pendingReadinessReason_);
    });
  }

  void requestInitialFit() {
    pendingInitialFit_ = true;
    scheduleInitialFit();
  }

  bool syncPreferredComposition() {
    if (!controller_) {
      return false;
    }

    const auto comp = resolvePreferredComposition();
    if (!comp) {
      return false;
    }

    // Only request an initial fit when the composition actually changes.
    // syncPreferredComposition() is called on every showEvent (including
    // QADS focus cycles) — always fitting would reset the user's zoom.
    const bool compositionChanged = (controller_->composition() != comp);
    controller_->setComposition(comp);
    controller_->start();
    if (compositionChanged) {
      autoStartPending_ = true;
      requestInitialFit();
    }
    return true;
  }

  void schedulePreferredCompositionRetry() {
    const int retryCount =
        property("artifactStartupCompositionRetry").toInt();
    if (retryCount >= 20) {
      return;
    }
    setProperty("artifactStartupCompositionRetry", retryCount + 1);
    QTimer::singleShot(250, this, [this]() {
      if (!controller_ || !isVisible() || window()->isMinimized()) {
        return;
      }
      if (syncPreferredComposition()) {
        setProperty("artifactStartupCompositionRetry", 0);
        return;
      }
      schedulePreferredCompositionRetry();
    });
  }

  void scheduleViewportReadinessCheck(const QString &reason, int delayMs = 16) {
    if (!controller_) {
      return;
    }
    pendingReadinessReason_ = reason;
    if (!readinessTimer_) {
      ensureViewportReady(reason);
      return;
    }
    readinessScheduled_ = true;
    readinessTimer_->start(std::max(0, delayMs));
  }

  void scheduleViewportInitializationRetry() {
    const int retryCount =
        property("artifactStartupViewportInitRetry").toInt();
    if (retryCount >= 20) {
      return;
    }
    qInfo() << "[CompositionEditor][Startup] scheduleViewportInitializationRetry"
            << "retry=" << retryCount
            << "visible=" << isVisible()
            << "minimized=" << window()->isMinimized();
    setProperty("artifactStartupViewportInitRetry", retryCount + 1);
    QTimer::singleShot(250, this, [this]() {
      qInfo() << "[CompositionEditor][Startup] retry fired"
              << "visible=" << isVisible()
              << "minimized=" << window()->isMinimized()
              << "controllerInitialized="
              << (controller_ ? controller_->isInitialized() : false);
      if (!controller_) {
        return;
      }
      if (!isVisible() || window()->isMinimized()) {
        scheduleViewportInitializationRetry();
        return;
      }
      if (!ensureViewportReady(QStringLiteral("startup-retry"))) {
        scheduleViewportInitializationRetry();
      }
    });
  }

  bool ensureViewportReady(const QString &reason) {
    if (!controller_) {
      return false;
    }

    const bool visible = isVisible();
    const bool minimized = window() ? window()->isMinimized() : false;
    const quintptr hostWinId =
        visible ? static_cast<quintptr>(winId()) : quintptr{0};
    const QSize logicalSize(width(), height());
    const float hostDpr = devicePixelRatioF();
    const QSize physicalSize(
        static_cast<int>(std::ceil(static_cast<float>(logicalSize.width()) *
                                   hostDpr)),
        static_cast<int>(std::ceil(static_cast<float>(logicalSize.height()) *
                                   hostDpr)));

    qInfo() << "[CompositionEditor][Readiness]"
            << "reason=" << reason
            << "visible=" << visible
            << "minimized=" << minimized
            << "size=" << logicalSize
            << "physicalSize=" << physicalSize
            << "dpr=" << hostDpr
            << "winId=" << hostWinId
            << "initialized=" << controller_->isInitialized();

    if (!visible || minimized || width() <= 0 || height() <= 0 ||
        hostWinId == 0) {
      return false;
    }

    bool initializedNow = false;
    if (!controller_->isInitialized()) {
      QElapsedTimer initTimer;
      initTimer.start();
      controller_->initialize(this);
      qInfo() << "[CompositionEditor][Readiness] initialize ms="
              << initTimer.elapsed();
      if (!controller_->isInitialized()) {
        return false;
      }
      initializedNow = true;
    }

    controller_->setViewportSize(
        ArtifactCore::Coordinates::screenLogicalExtent(
            static_cast<float>(width()), static_cast<float>(height())));

    auto *renderer = controller_->renderer();
    const bool hostChanged = lastReadyHostWinId_ != hostWinId;
    const bool physicalSizeChanged = lastReadyPhysicalSize_ != physicalSize;
    const bool dprChanged = std::abs(lastReadyDpr_ - hostDpr) > 0.001f;
    const bool needsSwapChain = initializedNow || !renderer ||
                                !renderer->hasSwapChain() || hostChanged ||
                                physicalSizeChanged || dprChanged;
    if (needsSwapChain) {
      QElapsedTimer swapChainTimer;
      swapChainTimer.start();
      controller_->recreateSwapChain(this);
      qInfo() << "[CompositionEditor][Readiness] recreateSwapChain ms="
              << swapChainTimer.elapsed()
              << "hostChanged=" << hostChanged
              << "physicalSizeChanged=" << physicalSizeChanged
              << "dprChanged=" << dprChanged;
      lastReadyHostWinId_ = hostWinId;
      lastReadyPhysicalSize_ = physicalSize;
      lastReadyDpr_ = hostDpr;
    }

    if (syncPreferredComposition()) {
      setProperty("artifactStartupViewportInitRetry", 0);
      setProperty("artifactStartupCompositionRetry", 0);
    } else {
      schedulePreferredCompositionRetry();
    }

    controller_->markRenderDirty();
    return true;
  }

  void setOverlayWidget(QWidget *overlayWidget) {
    overlayWidget_ = overlayWidget;
    if (overlayWidget_) {
      overlayWidget_->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
  }
  void setResizeCallback(std::function<void()> callback) {
    resizeCallback_ = std::move(callback);
  }
  void setActivatedCallback(std::function<void()> callback) {
    activatedCallback_ = std::move(callback);
  }
  void setViewportOrientationChangedCallback(
      std::function<void(const QQuaternion &)> callback) {
    viewportOrientationChangedCallback_ = std::move(callback);
  }
  bool isResizePending() const { return resizePending_; }
  QString navigationFeedbackLabel() const {
    // Fly / Walk shows its own control hint and live speed in the same chip.
    if (viewportNavigationActive()) {
      const auto mode = controller_ ? controller_->viewportNavigationMode()
                                    : CompositionRenderController::ViewportNavigationMode::Off;
      const bool fly =
          mode == CompositionRenderController::ViewportNavigationMode::Fly;
      const float speedScale =
          controller_ ? controller_->viewportNavigationSpeedScale() : 1.0f;
      return QStringLiteral("%1 x%2 | WASD Move | LMB/RMB Drag Look%3 | Wheel Speed | Shift 4x | Esc Exit")
          .arg(fly ? QStringLiteral("FLY") : QStringLiteral("WALK"))
          .arg(static_cast<double>(speedScale), 0, 'f', 2)
          .arg(fly ? QStringLiteral(" | Q/E Up/Down") : QString());
    }
    switch (navigationFeedbackMode_) {
    case NavigationFeedbackMode::Orbit:
      return QStringLiteral("ORBIT");
    case NavigationFeedbackMode::Pan:
      return QStringLiteral("PAN");
    case NavigationFeedbackMode::Zoom:
      return QStringLiteral("ZOOM");
    case NavigationFeedbackMode::None:
      break;
    }
    return QStringLiteral("Nav: Alt+LMB Orbit | MMB Pan | Wheel Zoom | Alt+2xClick Focus");
  }
  void setOverlayVisible(bool visible) {
    if (overlayWidget_) {
      overlayWidget_->setVisible(visible);
      if (visible) {
        overlayWidget_->raise();
      }
    }
  }

  void hideViewportOverlay() {
    viewportOverlayActions_.clear();
    viewportOverlayEnabledStates_.clear();
    if (controller_) {
      controller_->hideViewportOverlay();
    }
  }

  bool triggerViewportOverlayItem(const QPointF &viewportPos) {
    if (!controller_ || !controller_->isViewportOverlayVisible()) {
      return false;
    }
    const int index = controller_->viewportOverlayItemAt(
        ArtifactCore::Coordinates::screenLogicalPointFromQPointF(viewportPos));
    if (index < 0 || index >= static_cast<int>(viewportOverlayActions_.size())) {
      hideViewportOverlay();
      return true;
    }
    if (index >= static_cast<int>(viewportOverlayEnabledStates_.size()) ||
        !viewportOverlayEnabledStates_.at(index)) {
      return true;
    }
    auto action = viewportOverlayActions_.at(index);
    hideViewportOverlay();
    if (action) {
      action();
    }
    return true;
  }

  void showCommandPalette() {
    if (!controller_) {
      return;
    }
    const auto comp = currentComposition();
    auto *service = ArtifactProjectService::instance();
    auto *selection = ArtifactLayerSelectionManager::instance();
    const auto selectedLayers = selection ? selection->selectedLayers()
                                          : QSet<ArtifactAbstractLayerPtr>{};
    const int selectedCount = static_cast<int>(selectedLayers.size());
    QVector<ArtifactAbstractLayerPtr> orderedSelectedLayers;
    if (comp && !selectedLayers.isEmpty()) {
      for (const auto &layer : comp->allLayer()) {
        if (layer && selectedLayers.contains(layer)) {
          orderedSelectedLayers.push_back(layer);
        }
      }
    }
    QStringList items;
    QVector<std::function<void()>> actions;
    const auto add = [&](const QString &label, std::function<void()> action,
                         bool repeatable = false) {
      items.push_back(label);
      actions.push_back([this, label, action = std::move(action), repeatable]() {
        if (repeatable) {
          lastRepeatableAction_ = action;
          lastRepeatableActionLabel_ = label;
          lastRecipeDescriptor_ = QJsonObject{};
        }
        action();
        auto& config = ArtifactCore::LayeredConfigStore::instance();
        const QString usageKey = QStringLiteral("automation/commandUsage/%1")
                                     .arg(QString::number(static_cast<qulonglong>(qHash(label)), 16));
        config.setValue(usageKey, config.value(usageKey, 0).toInt() + 1);
        QStringList recent = config.value(
            QStringLiteral("automation/recentCommands")).toStringList();
        recent.removeAll(label);
        recent.prepend(label);
        while (recent.size() > 12) recent.removeLast();
        config.setValue(QStringLiteral("automation/recentCommands"), recent);
      });
    };
    if (lastRepeatableAction_) {
      add(QStringLiteral("Repeat Last Action: %1").arg(lastRepeatableActionLabel_),
          [this]() { if (lastRepeatableAction_) lastRepeatableAction_(); });
      add(QStringLiteral("Recipe: Save Last Action..."), [this]() {
        if (!lastRepeatableAction_) return;
        bool accepted = false;
        const QString name = QInputDialog::getText(
            this, QStringLiteral("Save Recipe"), QStringLiteral("Recipe name"),
            QLineEdit::Normal, lastRepeatableActionLabel_, &accepted).trimmed();
        if (!accepted || name.isEmpty()) return;
        actionRecipes_.insert(name, lastRepeatableAction_);
        if (!lastRecipeDescriptor_.isEmpty()) {
          auto& config = ArtifactCore::LayeredConfigStore::instance();
          const QByteArray stored = config.value(
              QStringLiteral("automation/parameterRecipes")).toByteArray();
          QJsonArray recipes = QJsonDocument::fromJson(stored).array();
          QJsonObject descriptor = lastRecipeDescriptor_;
          descriptor.insert(QStringLiteral("name"), name);
          bool replaced = false;
          for (int i = 0; i < recipes.size(); ++i) {
            if (recipes.at(i).toObject().value(QStringLiteral("name")).toString()
                    .compare(name, Qt::CaseInsensitive) == 0) {
              recipes[i] = descriptor;
              replaced = true;
              break;
            }
          }
          if (!replaced) recipes.append(descriptor);
          config.setValue(QStringLiteral("automation/parameterRecipes"),
                          QJsonDocument(recipes).toJson(QJsonDocument::Compact));
        }
      });
    }
    for (auto it = actionRecipes_.cbegin(); it != actionRecipes_.cend(); ++it) {
      const QString recipeName = it.key();
      const auto recipeAction = it.value();
      add(QStringLiteral("Recipe: %1").arg(recipeName), recipeAction, true);
    }
    {
      auto& config = ArtifactCore::LayeredConfigStore::instance();
      const QJsonArray recipes = QJsonDocument::fromJson(
          config.value(QStringLiteral("automation/parameterRecipes")).toByteArray()).array();
      for (const auto &value : recipes) {
        const QJsonObject descriptor = value.toObject();
        const QString name = descriptor.value(QStringLiteral("name")).toString();
        if (name.isEmpty() || actionRecipes_.contains(name)) continue;
        if (descriptor.value(QStringLiteral("actionId")).toString() ==
            QStringLiteral("batchRename")) {
          const QString baseName = descriptor.value(QStringLiteral("baseName")).toString();
          add(QStringLiteral("Recipe: %1 [Persistent]").arg(name),
              [baseName]() {
                auto *service = ArtifactProjectService::instance();
                auto *selection = ArtifactLayerSelectionManager::instance();
                const auto comp = service ? service->currentComposition().lock()
                                          : ArtifactCompositionPtr{};
                if (!service || !selection || !comp || baseName.isEmpty()) return;
                const auto selected = selection->selectedLayers();
                int index = 1;
                for (const auto &layer : comp->allLayer()) {
                  if (!layer || !selected.contains(layer) || layer->isLocked()) continue;
                  service->renameLayerInCurrentComposition(
                      layer->id(), QStringLiteral("%1 %2").arg(baseName).arg(index++));
                }
              }, true);
        }
      }
    }
    add(QStringLiteral("View: Reset View"), [this]() {
      if (controller_) controller_->resetView();
    });
    add(QStringLiteral("View: Zoom Fit"), [this]() {
      if (controller_) controller_->zoomFit();
    });
    add(QStringLiteral("View: Zoom Fit Selection"), [this]() {
      if (controller_) controller_->zoomFitSelection();
    });
    add(QStringLiteral("View: Zoom Fit Visible"), [this]() {
      if (controller_) controller_->zoomFitVisible();
    });
    add(QStringLiteral("View: Zoom Fit Work Area"), [this]() {
      if (controller_) controller_->zoomFitWorkArea();
    });
    add(QStringLiteral("View: Zoom 100%"), [this]() {
      if (controller_) controller_->zoom100();
    });
    // P0-1 Box zoom/crop command (palette only). The actual marquee is
    // driven by mouse press/release routed through ShortcutBindings; this
    // entry cancels an in-flight interaction for users who lost the cursor.
    add(QStringLiteral("View: Cancel Box Zoom"), [this]() {
      if (controller_) controller_->cancelBoxZoomInteraction();
    });
    // P0-2 Tumble pivot toggle: setting it requires a viewport position so
    // the palette action is the no-op clear path; UI handlers drive set.
    add(QStringLiteral("View: Clear Tumble Pivot"), [this]() {
      if (controller_) controller_->clearTumblePivot();
    });
    // Experimental Fly / Walk navigation. Viewport-only free camera; the
    // palette entry is the entry point so it never competes with an existing
    // viewport shortcut. Escape while focused on the viewport exits.
    add(QStringLiteral("View: Fly Navigation"), [this]() {
      if (!controller_) return;
      resetViewportNavigationInput();
      controller_->beginViewportNavigation(
          CompositionRenderController::ViewportNavigationMode::Fly);
      focusViewportAfterPalette();
    });
    add(QStringLiteral("View: Walk Navigation"), [this]() {
      if (!controller_) return;
      resetViewportNavigationInput();
      controller_->beginViewportNavigation(
          CompositionRenderController::ViewportNavigationMode::Walk);
      focusViewportAfterPalette();
    });
    add(QStringLiteral("View: Exit Fly / Walk Navigation"), [this]() {
      if (!controller_) return;
      resetViewportNavigationInput();
      controller_->endViewportNavigation();
    });
    // P0-3a Interactive Render Region toggle / clear.
    add(QStringLiteral("View: Toggle Interactive Render Region"), [this]() {
      if (!controller_) return;
      if (controller_->isInteractiveRenderRegionActive()) {
        controller_->clearInteractiveRenderRegion();
      }
    });
    // P0-4 Layer category visibility toggles. The palette exposes each
    // category so users can build the viewport mask without opening the
    // View menu.
    add(QStringLiteral("View: Show 3D Lights"), [this]() {
      if (controller_)
        controller_->toggleViewportLayerCategory(
            CompositionViewportLayerCategory::Light3D);
    });
    add(QStringLiteral("View: Show 3D Cameras"), [this]() {
      if (controller_)
        controller_->toggleViewportLayerCategory(
            CompositionViewportLayerCategory::Camera3D);
    });
    add(QStringLiteral("View: Show Audio Layers"), [this]() {
      if (controller_)
        controller_->toggleViewportLayerCategory(
            CompositionViewportLayerCategory::Audio);
    });
    add(QStringLiteral("View: Show Particle Layers"), [this]() {
      if (controller_)
        controller_->toggleViewportLayerCategory(
            CompositionViewportLayerCategory::Particle);
    });
    add(QStringLiteral("View: Reset Layer Category Filter"), [this]() {
      if (controller_)
        controller_->setViewportLayerCategoryMask(
            static_cast<CompositionViewportLayerCategoryMask>(
                CompositionViewportLayerCategory::All));
    });
    // P1-6: Autograph-style channel display variants. The presenter turns
    // the RGB SRV into unpremultiplied / luminance / matte and exposes the
    // result as the channel display SRV; the controller stores the mode and
    // the sync helper decides which SRV is active.
    add(QStringLiteral("View: Channel Straight (Unpremultiplied)"), [this]() {
      if (controller_)
        controller_->setViewportChannelDisplayMode(
            ViewportChannelDisplayMode::Unpremultiplied);
    });
    add(QStringLiteral("View: Channel Luminance"), [this]() {
      if (controller_)
        controller_->setViewportChannelDisplayMode(
            ViewportChannelDisplayMode::Luminance);
    });
    add(QStringLiteral("View: Channel Matte"), [this]() {
      if (controller_)
        controller_->setViewportChannelDisplayMode(
            ViewportChannelDisplayMode::Matte);
    });
    add(QStringLiteral("View: Toggle Quad Presentation"), [this]() {
      if (!controller_) return;
      const auto layout = controller_->presentationLayout();
      controller_->setPresentationLayout(
          layout == CompositionViewportPresentationLayout::Quad
              ? CompositionViewportPresentationLayout::Single
              : CompositionViewportPresentationLayout::Quad);
    });
    add(QStringLiteral("Selection: Focus Selected Layer"), [this]() {
      if (controller_) controller_->focusSelectedLayer();
    });
    add(QStringLiteral("Tool: Move"), [this]() {
      if (controller_) controller_->setGizmoMode(TransformGizmo::Mode::Move);
    });
    add(QStringLiteral("Tool: Rotate"), [this]() {
      if (controller_) controller_->setGizmoMode(TransformGizmo::Mode::Rotate);
    });
    add(QStringLiteral("Tool: Scale"), [this]() {
      if (controller_) controller_->setGizmoMode(TransformGizmo::Mode::Scale);
    });
    add(QStringLiteral("Tool: Full Gizmo"), [this]() {
      if (controller_) controller_->setGizmoMode(TransformGizmo::Mode::Full);
    });
    if (comp && selection && service) {
      add(QStringLiteral("Smart Select: All Layers"), [comp, selection]() {
        selection->clearSelection();
        for (const auto &layer : comp->allLayer()) {
          if (layer) selection->addToSelection(layer);
        }
      });
      add(QStringLiteral("Smart Select: Visible Layers"),
          [comp, selection, service]() {
            selection->clearSelection();
            for (const auto &layer : comp->allLayer()) {
              if (layer && service->isLayerVisibleInCurrentComposition(layer->id())) {
                selection->addToSelection(layer);
              }
            }
          });
      add(QStringLiteral("Smart Select: Locked Layers"),
          [comp, selection, service]() {
            selection->clearSelection();
            for (const auto &layer : comp->allLayer()) {
              if (layer && service->isLayerLockedInCurrentComposition(layer->id())) {
                selection->addToSelection(layer);
              }
            }
          });
      add(QStringLiteral("Smart Select: Name Contains..."),
          [this, comp, selection]() {
            bool accepted = false;
            const QString query = QInputDialog::getText(
                this, QStringLiteral("Smart Select"),
                QStringLiteral("Layer name contains"), QLineEdit::Normal,
                QString(), &accepted).trimmed();
            if (!accepted || query.isEmpty()) return;
            selection->clearSelection();
            for (const auto &layer : comp->allLayer()) {
              if (layer && layer->layerName().contains(query, Qt::CaseInsensitive)) {
                selection->addToSelection(layer);
              }
            }
          });
      if (selectedCount > 0 && !orderedSelectedLayers.isEmpty()) {
        add(QStringLiteral("Find Similar / Select Related..."),
            [this, comp, selection, orderedSelectedLayers]() {
              const auto anchor = orderedSelectedLayers.front();
              if (!anchor) return;
              const QStringList criteria{
                  QStringLiteral("Same Layer Type"),
                  QStringLiteral("Same Source Media"),
                  QStringLiteral("Same Parent"),
                  QStringLiteral("Same Effect Set"),
                  QStringLiteral("Same Font")};
              bool accepted = false;
              const QString criterion = QInputDialog::getItem(
                  this, QStringLiteral("Find Similar"),
                  QStringLiteral("Match criterion"), criteria, 0, false,
                  &accepted);
              if (!accepted) return;
              const auto sourcePath = [](const ArtifactAbstractLayerPtr &layer) {
                if (!layer) return QString();
                const QJsonObject json = layer->toJson();
                const QStringList keys{
                    QStringLiteral("video.sourcePath"), QStringLiteral("image.sourcePath"),
                    QStringLiteral("svg.sourcePath"), QStringLiteral("audio.sourcePath"),
                    QStringLiteral("sourcePath")};
                for (const QString &key : keys) {
                  const QString path = json.value(key).toString().trimmed();
                  if (!path.isEmpty()) {
                    const QFileInfo info(path);
                    const QString resolved = info.canonicalFilePath();
                    return (resolved.isEmpty() ? info.absoluteFilePath() : resolved).toCaseFolded();
                  }
                }
                return QString();
              };
              const auto effectIds = [](const ArtifactAbstractLayerPtr &layer) {
                QSet<QString> ids;
                if (!layer) return ids;
                for (const auto &effect : layer->getEffects()) {
                  if (effect) ids.insert(effect->effectID().toQString());
                }
                return ids;
              };
              const QString anchorSource = sourcePath(anchor);
              const auto anchorParent = anchor->parentLayer();
              const QSet<QString> anchorEffects = effectIds(anchor);
              const auto anchorText = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(anchor);
              const QString anchorFont = anchorText
                  ? anchorText->fontFamily().toQString().trimmed().toCaseFolded()
                  : QString();
              selection->clearSelection();
              int matched = 0;
              for (const auto &candidate : comp->allLayer()) {
                if (!candidate) continue;
                bool match = false;
                if (criterion == criteria.at(0)) {
                  match = candidate->type_index() == anchor->type_index();
                } else if (criterion == criteria.at(1)) {
                  match = !anchorSource.isEmpty() && sourcePath(candidate) == anchorSource;
                } else if (criterion == criteria.at(2)) {
                  const auto candidateParent = candidate->parentLayer();
                  match = (!anchorParent && !candidateParent) ||
                          (anchorParent && candidateParent &&
                           anchorParent->id() == candidateParent->id());
                } else if (criterion == criteria.at(3)) {
                  match = effectIds(candidate) == anchorEffects;
                } else if (criterion == criteria.at(4)) {
                  const auto text = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(candidate);
                  match = text && !anchorFont.isEmpty() &&
                          text->fontFamily().toQString().trimmed().toCaseFolded() == anchorFont;
                }
                if (match) {
                  selection->addToSelection(candidate);
                  ++matched;
                }
              }
              if (matched == 0) selection->addToSelection(anchor);
              QMessageBox::information(
                  this, QStringLiteral("Find Similar"),
                  QStringLiteral("Selected %1 related layer(s) by %2.")
                      .arg(std::max(1, matched)).arg(criterion));
            });
        add(QStringLiteral("Property Link: Copy Stable Reference..."),
            [this, comp, orderedSelectedLayers]() {
              const auto layer = orderedSelectedLayers.front();
              if (!layer || !comp) return;
              QStringList labels;
              QVector<QJsonObject> references;
              for (const auto &group : layer->getLayerPropertyGroups()) {
                for (const auto &property : group.allProperties()) {
                  if (!property || property->getName().trimmed().isEmpty()) continue;
                  labels.push_back(QStringLiteral("%1 / %2")
                                       .arg(group.name(), property->getName()));
                  QJsonObject reference;
                  reference.insert(QStringLiteral("schema"),
                                   QStringLiteral("artifact.property-reference.v1"));
                  reference.insert(QStringLiteral("compositionId"), comp->id().toString());
                  reference.insert(QStringLiteral("layerId"), layer->id().toString());
                  reference.insert(QStringLiteral("propertyPath"), property->getName());
                  reference.insert(QStringLiteral("propertyType"),
                                   static_cast<int>(property->getType()));
                  references.push_back(reference);
                }
              }
              if (labels.isEmpty()) {
                QMessageBox::information(this, QStringLiteral("Property Reference"),
                                         QStringLiteral("This layer exposes no referenceable properties."));
                return;
              }
              bool accepted = false;
              const QString selected = QInputDialog::getItem(
                  this, QStringLiteral("Copy Stable Property Reference"),
                  QStringLiteral("Property"), labels, 0, false, &accepted);
              const int index = labels.indexOf(selected);
              if (!accepted || index < 0) return;
              const QByteArray encoded = QJsonDocument(references.at(index))
                                             .toJson(QJsonDocument::Compact);
              if (auto *clipboard = QGuiApplication::clipboard()) {
                clipboard->setText(QString::fromUtf8(encoded));
              }
              QMessageBox::information(
                  this, QStringLiteral("Property Reference"),
                  QStringLiteral("Copied stable reference for %1.").arg(selected));
            });
        add(QStringLiteral("Property Link: Resolve Reference from Clipboard"),
            [this, comp, selection]() {
              auto *clipboard = QGuiApplication::clipboard();
              if (!clipboard || !comp) return;
              QJsonParseError error;
              const QJsonDocument document = QJsonDocument::fromJson(
                  clipboard->text().toUtf8(), &error);
              const QJsonObject reference = document.object();
              if (error.error != QJsonParseError::NoError ||
                  reference.value(QStringLiteral("schema")).toString() !=
                      QStringLiteral("artifact.property-reference.v1")) {
                QMessageBox::warning(this, QStringLiteral("Property Reference"),
                                     QStringLiteral("Clipboard does not contain a valid property reference."));
                return;
              }
              if (reference.value(QStringLiteral("compositionId")).toString() !=
                  comp->id().toString()) {
                QMessageBox::warning(this, QStringLiteral("Property Reference"),
                                     QStringLiteral("The reference belongs to another composition."));
                return;
              }
              const auto layer = comp->layerById(
                  LayerID(reference.value(QStringLiteral("layerId")).toString()));
              const QString propertyPath =
                  reference.value(QStringLiteral("propertyPath")).toString();
              bool found = false;
              if (layer) {
                for (const auto &group : layer->getLayerPropertyGroups()) {
                  for (const auto &property : group.allProperties()) {
                    if (property && property->getName() == propertyPath &&
                        static_cast<int>(property->getType()) ==
                            reference.value(QStringLiteral("propertyType")).toInt()) {
                      found = true;
                      break;
                    }
                  }
                  if (found) break;
                }
              }
              if (!layer || !found) {
                QMessageBox::warning(this, QStringLiteral("Property Reference"),
                                     QStringLiteral("The referenced layer or property no longer exists."));
                return;
              }
              selection->clearSelection();
              selection->addToSelection(layer);
              if (controller_) controller_->setSelectedLayerId(layer->id());
              QMessageBox::information(
                  this, QStringLiteral("Property Reference"),
                  QStringLiteral("Resolved %1 on %2.")
                      .arg(propertyPath, layer->layerName()));
            });
      }
      add(QStringLiteral("QA: Inspect Active Composition"),
          [this, comp, selection]() {
            QStringList issues;
            ArtifactAbstractLayerPtr firstProblemLayer;
            QHash<QString, int> nameCounts;
            const FrameRange compRange = comp->frameRange();
            const auto layers = comp->allLayer();
            if (layers.isEmpty()) {
              issues.push_back(QStringLiteral("Composition has no layers."));
            }
            for (const auto &layer : layers) {
              if (!layer) continue;
              const QString name = layer->layerName().trimmed();
              if (name.isEmpty()) {
                issues.push_back(QStringLiteral("Unnamed layer: %1").arg(layer->id().toString()));
                if (!firstProblemLayer) firstProblemLayer = layer;
              } else {
                nameCounts[name.toCaseFolded()] += 1;
              }
              const qint64 inFrame = layer->inPoint().framePosition();
              const qint64 outFrame = layer->outPoint().framePosition();
              if (outFrame <= inFrame) {
                issues.push_back(QStringLiteral("%1 has an empty or reversed timeline range.")
                                     .arg(name.isEmpty() ? layer->id().toString() : name));
                if (!firstProblemLayer) firstProblemLayer = layer;
              } else if (outFrame <= compRange.start() || inFrame >= compRange.end()) {
                issues.push_back(QStringLiteral("%1 is entirely outside the composition range.")
                                     .arg(name.isEmpty() ? layer->id().toString() : name));
                if (!firstProblemLayer) firstProblemLayer = layer;
              }
            }
            for (auto it = nameCounts.cbegin(); it != nameCounts.cend(); ++it) {
              if (it.value() > 1) {
                issues.push_back(QStringLiteral("Duplicate layer name: %1 (%2 layers)")
                                     .arg(it.key()).arg(it.value()));
              }
            }
            if (firstProblemLayer) {
              selection->clearSelection();
              selection->addToSelection(firstProblemLayer);
              if (controller_) controller_->setSelectedLayerId(firstProblemLayer->id());
            }
            QMessageBox::information(
                this, QStringLiteral("Composition QA"),
                issues.isEmpty()
                    ? QStringLiteral("No basic composition issues found.")
                    : QStringLiteral("%1 issue(s) found:\n\n%2")
                          .arg(issues.size()).arg(issues.join(QStringLiteral("\n"))));
          });
    }
    if (comp && service && selectedCount == 1 && *selectedLayers.cbegin()) {
      const LayerID selectedId = (*selectedLayers.cbegin())->id();
      add(QStringLiteral("Selected Layer: Duplicate"), [service, selectedId]() {
        service->duplicateLayerInCurrentComposition(selectedId);
      });
      add(QStringLiteral("Selected Layer: Split at Playhead"),
          [service, comp, selectedId]() {
            service->splitLayerWithUndo(comp->id(), selectedId);
          });
    }
    if (selectedCount > 0) {
      add(QStringLiteral("Selection: Focus"), [this]() {
        if (controller_) controller_->focusSelectedLayer();
      });
      add(QStringLiteral("Batch: Rename Selected Layers..."),
          [this, service, orderedSelectedLayers]() {
            if (!service || orderedSelectedLayers.isEmpty()) return;
            bool accepted = false;
            const QString baseName = QInputDialog::getText(
                this, QStringLiteral("Batch Rename"),
                QStringLiteral("Base name"), QLineEdit::Normal,
                QStringLiteral("Layer"), &accepted).trimmed();
            if (!accepted || baseName.isEmpty()) return;
            lastRecipeDescriptor_ = QJsonObject{
                {QStringLiteral("schema"), QStringLiteral("artifact.parameter-recipe.v1")},
                {QStringLiteral("actionId"), QStringLiteral("batchRename")},
                {QStringLiteral("baseName"), baseName}};
            int index = 1;
            for (const auto &layer : orderedSelectedLayers) {
              if (!layer || service->isLayerLockedInCurrentComposition(layer->id())) {
                continue;
              }
              service->renameLayerInCurrentComposition(
                  layer->id(), QStringLiteral("%1 %2").arg(baseName).arg(index++));
            }
          }, true);
      add(QStringLiteral("Batch: Duplicate Selected Layers"),
          [service, orderedSelectedLayers]() {
            if (!service) return;
            for (const auto &layer : orderedSelectedLayers) {
              if (layer) service->duplicateLayerInCurrentComposition(layer->id());
            }
          }, true);
      add(QStringLiteral("Batch: Trim Composition to Selection"),
          [this, comp, orderedSelectedLayers]() {
            if (!comp || orderedSelectedLayers.isEmpty()) return;
            if (QMessageBox::question(
                    this, QStringLiteral("Trim Composition"),
                    QStringLiteral("Trim the composition and work area to the selected layers?"))
                != QMessageBox::Yes) return;
            qint64 minIn = std::numeric_limits<qint64>::max();
            qint64 maxOut = std::numeric_limits<qint64>::min();
            for (const auto &layer : orderedSelectedLayers) {
              if (!layer || layer->isLocked()) continue;
              minIn = std::min(minIn, layer->inPoint().framePosition());
              maxOut = std::max(maxOut, layer->outPoint().framePosition());
            }
            if (minIn == std::numeric_limits<qint64>::max() ||
                maxOut == std::numeric_limits<qint64>::min()) return;
            const FrameRange range(std::max<qint64>(0, minIn),
                                   std::max<qint64>(minIn + 1, maxOut));
            comp->setFrameRange(range);
            if (auto *playback = ArtifactPlaybackService::instance()) {
              (void)playback->setWorkAreaRange(comp, range);
            } else {
              comp->setWorkAreaRange(range);
            }
          }, true);
      auto &clipboard = ArtifactCore::ClipboardManager::instance();
      clipboard.syncFromSystemClipboard();
      if (clipboard.hasPropertyValue()) {
        const QString propertyPath = clipboard.pastePropertyPath();
        const QVariant propertyValue = clipboard.pastePropertyValue();
        add(QStringLiteral("Paste Special: Property Value (%1)").arg(propertyPath),
            [comp, orderedSelectedLayers, propertyPath, propertyValue]() {
              if (!comp || propertyPath.trimmed().isEmpty()) return;
              bool changed = false;
              for (const auto &layer : orderedSelectedLayers) {
                if (!layer || layer->isLocked()) continue;
                if (layer->setLayerPropertyValue(propertyPath, propertyValue)) {
                  layer->changed();
                  changed = true;
                }
              }
              if (changed) comp->changed();
            }, true);
      }
    }
    if (selectedCount > 1) {
      add(QStringLiteral("Auto Stagger..."),
          [this, comp, orderedSelectedLayers]() {
            if (!comp || orderedSelectedLayers.size() < 2) return;
            bool accepted = false;
            const QStringList modes{
                QStringLiteral("Layer Order"),
                QStringLiteral("Reverse Layer Order"),
                QStringLiteral("Center Out"),
                QStringLiteral("Deterministic Random")};
            const QString mode = QInputDialog::getItem(
                this, QStringLiteral("Auto Stagger"), QStringLiteral("Order"),
                modes, 0, false, &accepted);
            if (!accepted) return;
            const QStringList placementModes{
                QStringLiteral("Start Interval"),
                QStringLiteral("End Interval"),
                QStringLiteral("Overlap by Frames")};
            const QString placementMode = QInputDialog::getItem(
                this, QStringLiteral("Auto Stagger"),
                QStringLiteral("Placement"), placementModes, 0, false,
                &accepted);
            if (!accepted) return;
            const QStringList anchorModes{
                QStringLiteral("Earliest Selected In"),
                QStringLiteral("Current Playhead"),
                QStringLiteral("First in Applied Order")};
            const QString anchorMode = QInputDialog::getItem(
                this, QStringLiteral("Auto Stagger"), QStringLiteral("Anchor"),
                anchorModes, 0, false, &accepted);
            if (!accepted) return;
            const int step = QInputDialog::getInt(
                this, QStringLiteral("Auto Stagger"),
                placementMode == placementModes.at(2)
                    ? QStringLiteral("Overlap frames")
                    : QStringLiteral("Frame interval"),
                4, placementMode == placementModes.at(2) ? 0 : -100000,
                100000, 1,
                &accepted);
            if (!accepted) return;
            QVector<ArtifactAbstractLayerPtr> layers = orderedSelectedLayers;
            if (mode == modes.at(1)) {
              std::reverse(layers.begin(), layers.end());
            } else if (mode == modes.at(2)) {
              QVector<ArtifactAbstractLayerPtr> centerOut;
              centerOut.reserve(layers.size());
              int left = (layers.size() - 1) / 2;
              int right = left + 1;
              centerOut.push_back(layers.at(left--));
              while (left >= 0 || right < layers.size()) {
                if (right < layers.size()) centerOut.push_back(layers.at(right++));
                if (left >= 0) centerOut.push_back(layers.at(left--));
              }
              layers = std::move(centerOut);
            } else if (mode == modes.at(3)) {
              std::sort(layers.begin(), layers.end(),
                        [comp](const auto &lhs, const auto &rhs) {
                          const QString seed = comp->id().toString();
                          const uint lhsHash = qHash(seed + (lhs ? lhs->id().toString() : QString()));
                          const uint rhsHash = qHash(seed + (rhs ? rhs->id().toString() : QString()));
                          return lhsHash == rhsHash
                              ? (lhs && rhs && lhs->id().toString() < rhs->id().toString())
                              : lhsHash < rhsHash;
                        });
            }
            qint64 anchorIn = layers.front()->inPoint().framePosition();
            if (anchorMode == anchorModes.at(0)) {
              for (const auto &layer : layers) {
                if (layer) anchorIn = std::min(anchorIn, layer->inPoint().framePosition());
              }
            } else if (anchorMode == anchorModes.at(1)) {
              if (auto *playback = ArtifactPlaybackService::instance()) {
                anchorIn = playback->currentFrame().framePosition();
              }
            }
            const qint64 firstDuration = std::max<qint64>(
                1, layers.front()->outPoint().framePosition() -
                       layers.front()->inPoint().framePosition());
            const qint64 anchorOut = anchorIn + firstDuration;
            qint64 overlapCursor = anchorIn;
            int position = 0;
            QJsonArray beforeRecords;
            QJsonArray afterRecords;
            QStringList staggerPreview;
            QSet<qint64> targetStarts;
            bool targetCollision = false;
            for (const auto &layer : layers) {
              if (!layer || layer->isLocked() || layer->isTimingLocked()) continue;
              const qint64 duration = std::max<qint64>(
                  1, layer->outPoint().framePosition() -
                         layer->inPoint().framePosition());
              qint64 target = anchorIn;
              if (placementMode == placementModes.at(1)) {
                target = anchorOut + static_cast<qint64>(position) * step - duration;
              } else if (placementMode == placementModes.at(2)) {
                target = overlapCursor;
                overlapCursor += std::max<qint64>(1, duration - step);
              } else {
                target = anchorIn + static_cast<qint64>(position) * step;
              }
              ++position;
              target = std::max<qint64>(0, target);
              if (targetStarts.contains(target)) targetCollision = true;
              targetStarts.insert(target);
              const qint64 delta = target - layer->inPoint().framePosition();
              if (delta == 0) continue;
              QJsonObject before;
              before.insert(QStringLiteral("id"), layer->id().toString());
              before.insert(QStringLiteral("in"), layer->inPoint().framePosition());
              before.insert(QStringLiteral("out"), layer->outPoint().framePosition());
              before.insert(QStringLiteral("start"), layer->startTime().framePosition());
              beforeRecords.append(before);
              QJsonObject after = before;
              after.insert(QStringLiteral("in"), before.value(QStringLiteral("in")).toVariant().toLongLong() + delta);
              after.insert(QStringLiteral("out"), before.value(QStringLiteral("out")).toVariant().toLongLong() + delta);
              after.insert(QStringLiteral("start"), before.value(QStringLiteral("start")).toVariant().toLongLong() + delta);
              afterRecords.append(after);
              staggerPreview.push_back(
                  QStringLiteral("%1  %2 -> %3")
                      .arg(layer->layerName())
                      .arg(before.value(QStringLiteral("in")).toVariant().toLongLong())
                      .arg(target));
            }
            if (afterRecords.isEmpty()) {
              QMessageBox::information(this, QStringLiteral("Auto Stagger"),
                                       QStringLiteral("No layer timing changes are required."));
              return;
            }
            QString staggerPreviewText = staggerPreview.mid(0, 12).join(QStringLiteral("\n"));
            if (staggerPreview.size() > 12) {
              staggerPreviewText += QStringLiteral("\n... and %1 more")
                                        .arg(staggerPreview.size() - 12);
            }
            const QString collisionWarning = targetCollision
                ? QStringLiteral("\n\nWarning: multiple layers resolve to the same start frame.")
                : QString();
            if (QMessageBox::question(
                    this, QStringLiteral("Confirm Auto Stagger"),
                    QStringLiteral("Apply these timing changes?\n\n%1%2")
                        .arg(staggerPreviewText, collisionWarning)) != QMessageBox::Yes) {
              return;
            }
            const ArtifactCompositionWeakPtr weakComp(comp);
            const auto restore = [weakComp](const QByteArray &state) {
              const auto targetComp = weakComp.lock();
              if (!targetComp) return false;
              const QJsonArray records = QJsonDocument::fromJson(state).array();
              for (const auto &value : records) {
                const QJsonObject record = value.toObject();
                const auto layer = targetComp->layerById(
                    LayerID(record.value(QStringLiteral("id")).toString()));
                if (!layer) continue;
                layer->setTimelineWindow(
                    FramePosition(record.value(QStringLiteral("in")).toVariant().toLongLong()),
                    FramePosition(record.value(QStringLiteral("out")).toVariant().toLongLong()));
                layer->setStartTime(FramePosition(
                    record.value(QStringLiteral("start")).toVariant().toLongLong()));
                layer->changed();
              }
              targetComp->changed();
              return true;
            };
            const QByteArray beforeState =
                QJsonDocument(beforeRecords).toJson(QJsonDocument::Compact);
            const QByteArray afterState =
                QJsonDocument(afterRecords).toJson(QJsonDocument::Compact);
            bool applied = false;
            if (auto* manager = UndoManager::instance()) {
              applied = manager->push(std::make_unique<LayoutSnapshotCommand>(
                  QStringLiteral("Auto Stagger"), beforeState, afterState,
                  restore));
            } else {
              applied = restore(afterState);
            }
            if (!applied) {
              QMessageBox::warning(
                  this, QStringLiteral("Auto Stagger"),
                  QStringLiteral("The timing changes could not be applied."));
              return;
            }
          }, true);
      add(QStringLiteral("Batch: Sequence Layers End-to-End"),
          [this, comp, orderedSelectedLayers]() {
            if (!comp || orderedSelectedLayers.size() < 2) return;
            if (QMessageBox::question(
                    this, QStringLiteral("Sequence Layers"),
                    QStringLiteral("Place selected layers end-to-end in layer order?"))
                != QMessageBox::Yes) return;
            QJsonArray beforeRecords;
            for (const auto &layer : orderedSelectedLayers) {
              if (!layer || layer->isLocked()) continue;
              beforeRecords.append(QJsonObject{
                  {QStringLiteral("id"), layer->id().toString()},
                  {QStringLiteral("in"), layer->inPoint().framePosition()},
                  {QStringLiteral("out"), layer->outPoint().framePosition()},
                  {QStringLiteral("start"), layer->startTime().framePosition()}});
            }
            qint64 cursor = orderedSelectedLayers.front()->outPoint().framePosition();
            for (int i = 1; i < orderedSelectedLayers.size(); ++i) {
              const auto &layer = orderedSelectedLayers[i];
              if (!layer || layer->isLocked()) continue;
              const qint64 delta = cursor - layer->inPoint().framePosition();
              layer->slideTimingBy(delta);
              layer->changed();
              cursor = layer->outPoint().framePosition();
            }
            QJsonArray afterRecords;
            for (const auto &layer : orderedSelectedLayers) {
              if (!layer || layer->isLocked()) continue;
              afterRecords.append(QJsonObject{
                  {QStringLiteral("id"), layer->id().toString()},
                  {QStringLiteral("in"), layer->inPoint().framePosition()},
                  {QStringLiteral("out"), layer->outPoint().framePosition()},
                  {QStringLiteral("start"), layer->startTime().framePosition()}});
            }
            if (beforeRecords == afterRecords) return;
            const ArtifactCompositionWeakPtr weakComp(comp);
            const auto restore = [weakComp](const QByteArray &state) {
              const auto targetComp = weakComp.lock();
              if (!targetComp) return false;
              for (const auto &value : QJsonDocument::fromJson(state).array()) {
                const QJsonObject record = value.toObject();
                const auto layer = targetComp->layerById(
                    LayerID(record.value(QStringLiteral("id")).toString()));
                if (!layer) continue;
                layer->setTimelineWindow(
                    FramePosition(record.value(QStringLiteral("in")).toVariant().toLongLong()),
                    FramePosition(record.value(QStringLiteral("out")).toVariant().toLongLong()));
                layer->setStartTime(FramePosition(
                    record.value(QStringLiteral("start")).toVariant().toLongLong()));
                layer->changed();
              }
              targetComp->changed();
              return true;
            };
            const QByteArray beforeState =
                QJsonDocument(beforeRecords).toJson(QJsonDocument::Compact);
            const QByteArray afterState =
                QJsonDocument(afterRecords).toJson(QJsonDocument::Compact);
            bool applied = false;
            if (auto* manager = UndoManager::instance()) {
              applied = manager->push(std::make_unique<LayoutSnapshotCommand>(
                  QStringLiteral("Sequence Layers End-to-End"), beforeState,
                  afterState, restore));
            } else {
              applied = restore(afterState);
            }
            if (!applied) {
              restore(beforeState);
            }
          }, true);
      add(QStringLiteral("Batch: Match Duration to First Layer"),
          [this, comp, orderedSelectedLayers]() {
            if (!comp || orderedSelectedLayers.size() < 2 ||
                !orderedSelectedLayers.front()) return;
            if (QMessageBox::question(
                    this, QStringLiteral("Match Layer Duration"),
                    QStringLiteral("Match every selected layer to the first layer's duration?"))
                != QMessageBox::Yes) return;
            const qint64 duration = std::max<qint64>(
                1, orderedSelectedLayers.front()->outPoint().framePosition() -
                       orderedSelectedLayers.front()->inPoint().framePosition());
            QJsonArray beforeRecords;
            for (const auto &layer : orderedSelectedLayers) {
              if (!layer || layer->isLocked()) continue;
              beforeRecords.append(QJsonObject{
                  {QStringLiteral("id"), layer->id().toString()},
                  {QStringLiteral("in"), layer->inPoint().framePosition()},
                  {QStringLiteral("out"), layer->outPoint().framePosition()},
                  {QStringLiteral("start"), layer->startTime().framePosition()}});
            }
            for (int i = 1; i < orderedSelectedLayers.size(); ++i) {
              const auto &layer = orderedSelectedLayers[i];
              if (!layer || layer->isLocked()) continue;
              layer->setOutPoint(FramePosition(
                  layer->inPoint().framePosition() + duration));
              layer->changed();
            }
            QJsonArray afterRecords;
            for (const auto &layer : orderedSelectedLayers) {
              if (!layer || layer->isLocked()) continue;
              afterRecords.append(QJsonObject{
                  {QStringLiteral("id"), layer->id().toString()},
                  {QStringLiteral("in"), layer->inPoint().framePosition()},
                  {QStringLiteral("out"), layer->outPoint().framePosition()},
                  {QStringLiteral("start"), layer->startTime().framePosition()}});
            }
            if (beforeRecords == afterRecords) return;
            const ArtifactCompositionWeakPtr weakComp(comp);
            const auto restore = [weakComp](const QByteArray &state) {
              const auto targetComp = weakComp.lock();
              if (!targetComp) return false;
              for (const auto &value : QJsonDocument::fromJson(state).array()) {
                const QJsonObject record = value.toObject();
                const auto layer = targetComp->layerById(
                    LayerID(record.value(QStringLiteral("id")).toString()));
                if (!layer) continue;
                layer->setTimelineWindow(
                    FramePosition(record.value(QStringLiteral("in")).toVariant().toLongLong()),
                    FramePosition(record.value(QStringLiteral("out")).toVariant().toLongLong()));
                layer->setStartTime(FramePosition(
                    record.value(QStringLiteral("start")).toVariant().toLongLong()));
                layer->changed();
              }
              targetComp->changed();
              return true;
            };
            const QByteArray beforeState =
                QJsonDocument(beforeRecords).toJson(QJsonDocument::Compact);
            const QByteArray afterState =
                QJsonDocument(afterRecords).toJson(QJsonDocument::Compact);
            bool applied = false;
            if (auto* manager = UndoManager::instance()) {
              applied = manager->push(std::make_unique<LayoutSnapshotCommand>(
                  QStringLiteral("Match Layer Duration"), beforeState,
                  afterState, restore));
            } else {
              applied = restore(afterState);
            }
            if (!applied) {
              restore(beforeState);
            }
          }, true);
    }
    if (selectedCount > 0) {
      add(QStringLiteral("Safety: Inspect and Delete Selected Layers..."),
          [this, service, comp, selection, orderedSelectedLayers]() {
            if (!service || !comp || orderedSelectedLayers.isEmpty()) return;
            QSet<LayerID> selectedIds;
            int selectedEffectCount = 0;
            for (const auto &layer : orderedSelectedLayers) {
              if (!layer) continue;
              selectedIds.insert(layer->id());
              selectedEffectCount += layer->effectCount();
            }
            QStringList dependencies;
            for (const auto &candidate : comp->allLayer()) {
              if (!candidate || selectedIds.contains(candidate->id())) continue;
              if (selectedIds.contains(candidate->parentLayerId())) {
                dependencies.push_back(QStringLiteral("Parent: %1 depends on a selected layer")
                                           .arg(candidate->layerName()));
              }
              for (const auto &matte : candidate->matteReferences()) {
                if (!matte.enabled || matte.sourceLayerId.isNil()) continue;
                if (selectedIds.contains(matte.sourceLayerId)) {
                  dependencies.push_back(QStringLiteral("Matte: %1 uses a selected layer")
                                             .arg(candidate->layerName()));
                  break;
                }
              }
              if (const auto parametric =
                      ArtifactCore::dynamicPointerCast<ArtifactParametricCompositionLayer>(candidate)) {
                for (const auto &binding : parametric->parametricInstance().inputBindings()) {
                  if (selectedIds.contains(binding.sourceLayerId)) {
                    dependencies.push_back(
                        QStringLiteral("Published/Input Control: %1 uses a selected source layer")
                            .arg(candidate->layerName()));
                    break;
                  }
                }
              }
              for (const auto &group : candidate->getLayerPropertyGroups()) {
                for (const auto &property : group.allProperties()) {
                  if (!property || property->getExpression().trimmed().isEmpty()) continue;
                  const QString expression = property->getExpression();
                  bool referencesSelection = false;
                  for (const auto &selectedLayer : orderedSelectedLayers) {
                    if (selectedLayer &&
                        (expression.contains(selectedLayer->id().toString()) ||
                         expression.contains(selectedLayer->layerName()))) {
                      referencesSelection = true;
                      break;
                    }
                  }
                  if (referencesSelection) {
                    dependencies.push_back(
                        QStringLiteral("Expression: %1 / %2 references the selection")
                            .arg(candidate->layerName(), property->getName()));
                  }
                }
              }
            }
            QString dependencyText = dependencies.mid(0, 16).join(QStringLiteral("\n"));
            if (dependencies.size() > 16) {
              dependencyText += QStringLiteral("\n... and %1 more")
                                    .arg(dependencies.size() - 16);
            }
            if (dependencyText.isEmpty()) {
              dependencyText = QStringLiteral("No external parent, matte, or expression references found.");
            }
            const QString warning = QStringLiteral(
                "Selected layers: %1\nEffects removed with selection: %2\n\n%3\n\n"
                "Delete the selected layers? The operation will be added to Undo history.")
                    .arg(selectedIds.size()).arg(selectedEffectCount).arg(dependencyText);
            if (QMessageBox::warning(
                    this, QStringLiteral("Safe Delete Review"), warning,
                    QMessageBox::Yes | QMessageBox::Cancel,
                    QMessageBox::Cancel)
                != QMessageBox::Yes) return;
            auto macro = std::make_unique<MacroUndoCommand>(
                QStringLiteral("Safe Delete Layers"));
            int removed = 0;
            for (const auto &layer : orderedSelectedLayers) {
              if (!layer) continue;
              macro->addChild(std::make_unique<RemoveLayerCommand>(comp, layer));
              ++removed;
            }
            auto* manager = UndoManager::instance();
            bool applied = false;
            if (removed > 0) {
              if (manager) {
                applied = manager->push(std::move(macro));
              } else {
                macro->redo();
                applied = macro->lastOperationSucceeded();
              }
            }
            if (removed > 0 && !applied) {
              return;
            }
            selection->clearSelection();
            QMessageBox::information(this, QStringLiteral("Safe Delete"),
                                     QStringLiteral("Removed %1 layer(s).").arg(removed));
          });
      add(QStringLiteral("Keyframe Cleanup: Remove Redundant Keys"),
          [this, orderedSelectedLayers]() {
            auto macro = std::make_unique<MacroUndoCommand>(
                QStringLiteral("Clean Redundant Keyframes"));
            int removedTotal = 0;
            for (const auto &layer : orderedSelectedLayers) {
              if (!layer || layer->isLocked()) continue;
              for (const auto &group : layer->getLayerPropertyGroups()) {
                for (const auto &property : group.allProperties()) {
                  if (!property || !property->isAnimatable()) continue;
                  const auto before = property->getKeyFrames();
                  if (before.size() < 3) continue;
                  std::vector<ArtifactCore::KeyFrame> after;
                  after.reserve(before.size());
                  after.push_back(before.front());
                  const auto approximatelyEqual = [](const QVariant &lhs,
                                                     const QVariant &rhs) {
                    if (!lhs.isValid() || !rhs.isValid()) return lhs == rhs;
                    bool lhsNumeric = false;
                    bool rhsNumeric = false;
                    const double a = lhs.toDouble(&lhsNumeric);
                    const double b = rhs.toDouble(&rhsNumeric);
                    if (lhsNumeric && rhsNumeric) {
                      const double scale = std::max({1.0, std::abs(a), std::abs(b)});
                      return std::abs(a - b) <= 0.0001 * scale;
                    }
                    return lhs == rhs;
                  };
                  for (size_t i = 1; i + 1 < before.size(); ++i) {
                    const QVariant previous = after.back().value.isValid()
                        ? after.back().value : property->getValue();
                    const QVariant current = before[i].value.isValid()
                        ? before[i].value : property->getValue();
                    const QVariant next = before[i + 1].value.isValid()
                        ? before[i + 1].value : property->getValue();
                    if (approximatelyEqual(previous, current) &&
                        approximatelyEqual(current, next)) {
                      ++removedTotal;
                      continue;
                    }
                    after.push_back(before[i]);
                  }
                  after.push_back(before.back());
                  if (after.size() == before.size()) continue;
                  macro->addChild(std::make_unique<SetLayerPropertyKeyframesCommand>(
                      layer, property->getName(), before, after,
                      QStringLiteral("Clean %1").arg(property->getName())));
                }
              }
            }
            if (removedTotal == 0) {
              QMessageBox::information(this, QStringLiteral("Keyframe Cleanup"),
                                       QStringLiteral("No redundant keyframes were found."));
              return;
            }
            if (QMessageBox::question(
                    this, QStringLiteral("Keyframe Cleanup"),
                    QStringLiteral("Remove %1 redundant keyframe(s)?")
                        .arg(removedTotal)) != QMessageBox::Yes) return;
            auto* manager = UndoManager::instance();
            bool applied = false;
            if (manager) {
              applied = manager->push(std::move(macro));
            } else {
              macro->redo();
              applied = macro->lastOperationSucceeded();
            }
            if (!applied) {
              QMessageBox::warning(
                  this, QStringLiteral("Keyframe Cleanup"),
                  QStringLiteral("The keyframe cleanup could not be applied."));
              return;
            }
          }, true);
      add(QStringLiteral("Adaptive Text Fit..."),
          [this, comp, orderedSelectedLayers]() {
            if (!comp) return;
            QVector<ArtifactCore::SharedPtr<ArtifactTextLayer>> textLayers;
            for (const auto &layer : orderedSelectedLayers) {
              if (auto text = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer);
                  text && !text->isLocked()) {
                textLayers.push_back(text);
              }
            }
            if (textLayers.isEmpty()) {
              QMessageBox::information(this, QStringLiteral("Adaptive Text Fit"),
                                       QStringLiteral("No editable text layers are selected."));
              return;
            }
            bool accepted = false;
            const double minimumSize = QInputDialog::getDouble(
                this, QStringLiteral("Adaptive Text Fit"),
                QStringLiteral("Minimum font size"), 12.0, 1.0, 512.0, 1,
                &accepted);
            if (!accepted) return;
            const QSize compSize = comp->effectiveCompositionSize();
            QJsonArray beforeRecords;
            QJsonArray afterRecords;
            QStringList preview;
            for (const auto &text : textLayers) {
              const QString content = text->text().toQString();
              if (content.isEmpty()) continue;
              const qreal targetWidth = text->maxWidth() > 0.0f
                  ? text->maxWidth() : std::max(1.0, compSize.width() * 0.8);
              const qreal targetHeight = text->boxHeight() > 0.0f
                  ? text->boxHeight() : std::max(1.0, compSize.height() * 0.8);
              const double oldSize = text->fontSize();
              double fittedSize = oldSize;
              while (fittedSize > minimumSize) {
                QFont font(text->fontFamily().toQString());
                font.setPointSizeF(fittedSize);
                const QFontMetricsF metrics(font);
                const QRectF measured = metrics.boundingRect(
                    QRectF(0.0, 0.0, targetWidth, targetHeight * 4.0),
                    Qt::TextWordWrap, content);
                if (measured.width() <= targetWidth &&
                    measured.height() <= targetHeight) break;
                fittedSize = std::max(minimumSize, fittedSize - 1.0);
              }
              if (std::abs(fittedSize - oldSize) <= 0.001) continue;
              QJsonObject before;
              before.insert(QStringLiteral("id"), text->id().toString());
              before.insert(QStringLiteral("size"), oldSize);
              beforeRecords.append(before);
              QJsonObject after = before;
              after.insert(QStringLiteral("size"), fittedSize);
              afterRecords.append(after);
              preview.push_back(QStringLiteral("%1  %2 -> %3 pt")
                                    .arg(text->layerName())
                                    .arg(oldSize, 0, 'f', 1)
                                    .arg(fittedSize, 0, 'f', 1));
            }
            if (afterRecords.isEmpty()) {
              QMessageBox::information(this, QStringLiteral("Adaptive Text Fit"),
                                       QStringLiteral("All selected text already fits."));
              return;
            }
            if (QMessageBox::question(
                    this, QStringLiteral("Adaptive Text Fit"),
                    QStringLiteral("Apply font-size fitting?\n\n%1")
                        .arg(preview.mid(0, 12).join(QStringLiteral("\n"))))
                != QMessageBox::Yes) return;
            const ArtifactCompositionWeakPtr weakComp(comp);
            const auto restore = [weakComp](const QByteArray &state) {
              const auto targetComp = weakComp.lock();
              if (!targetComp) return false;
              const QJsonArray records = QJsonDocument::fromJson(state).array();
              for (const auto &value : records) {
                const QJsonObject record = value.toObject();
                const auto text = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(
                    targetComp->layerById(LayerID(record.value(QStringLiteral("id")).toString())));
                if (!text) continue;
                text->setFontSize(static_cast<float>(
                    record.value(QStringLiteral("size")).toDouble()));
                text->changed();
              }
              targetComp->changed();
              return true;
            };
            const QByteArray beforeState =
                QJsonDocument(beforeRecords).toJson(QJsonDocument::Compact);
            const QByteArray afterState =
                QJsonDocument(afterRecords).toJson(QJsonDocument::Compact);
            bool applied = false;
            if (auto* manager = UndoManager::instance()) {
              applied = manager->push(std::make_unique<LayoutSnapshotCommand>(
                  QStringLiteral("Adaptive Text Fit"), beforeState, afterState,
                  restore));
            } else {
              applied = restore(afterState);
            }
            if (!applied) {
              QMessageBox::warning(
                  this, QStringLiteral("Adaptive Text Fit"),
                  QStringLiteral("The font-size changes could not be applied."));
              return;
            }
          }, true);
      add(QStringLiteral("Quick Replace Selected Sources..."),
          [this, service, comp, orderedSelectedLayers]() {
            if (!service || !comp || orderedSelectedLayers.isEmpty()) return;
            QString currentPath;
            const QJsonObject firstJson = orderedSelectedLayers.front()->toJson();
            const QStringList sourceKeys{
                QStringLiteral("video.sourcePath"),
                QStringLiteral("image.sourcePath"),
                QStringLiteral("svg.sourcePath"),
                QStringLiteral("audio.sourcePath"),
                QStringLiteral("sourcePath")};
            for (const QString &key : sourceKeys) {
              currentPath = firstJson.value(key).toString().trimmed();
              if (!currentPath.isEmpty()) break;
            }
            const QStringList paths = QFileDialog::getOpenFileNames(
                this, QStringLiteral("Quick Replace Selected Sources"),
                currentPath.isEmpty() ? QString()
                                      : QFileInfo(currentPath).absolutePath(),
                QStringLiteral("Media Files (*.png *.jpg *.jpeg *.bmp *.tif *.tiff *.dpx *.webp *.exr *.svg *.mp4 *.mov *.mkv *.avi *.webm *.m4v *.mpg *.mpeg *.mxf *.gif *.wav *.mp3 *.aac *.flac *.ogg);;All Files (*.*)"));
            if (paths.isEmpty()) return;
            QString mappingMode = QStringLiteral("One Source for All");
            if (paths.size() > 1) {
              const QStringList mappingModes{
                  QStringLiteral("Layer Order"),
                  QStringLiteral("Match Layer Name to Filename")};
              bool mappingAccepted = false;
              mappingMode = QInputDialog::getItem(
                  this, QStringLiteral("Quick Replace"),
                  QStringLiteral("File assignment"), mappingModes, 0, false,
                  &mappingAccepted);
              if (!mappingAccepted) return;
            }
            int replaced = 0;
            int skipped = 0;
            QJsonArray beforeRecords;
            QJsonArray afterRecords;
            QSet<QString> assignedPaths;
            QStringList assignmentPreview;
            const auto normalizedMatchName = [](const QString &text) {
              QString normalized;
              const QString folded = text.toCaseFolded();
              normalized.reserve(folded.size());
              for (const QChar ch : folded) {
                if (ch.isLetterOrNumber()) normalized.append(ch);
              }
              return normalized;
            };
            for (int i = 0; i < orderedSelectedLayers.size(); ++i) {
              const auto &layer = orderedSelectedLayers.at(i);
              if (!layer || layer->isLocked()) {
                ++skipped;
                continue;
              }
              QString path;
              if (paths.size() == 1) {
                path = paths.front();
              } else if (mappingMode == QStringLiteral("Layer Order")) {
                if (i < paths.size()) path = paths.at(i);
              } else {
                const QString layerName = layer->layerName().trimmed();
                const QString normalizedLayerName = normalizedMatchName(layerName);
                for (const QString &candidate : paths) {
                  const QString fileName = QFileInfo(candidate).completeBaseName().trimmed();
                  const QString normalizedFileName = normalizedMatchName(fileName);
                  if (!assignedPaths.contains(candidate) &&
                      !normalizedLayerName.isEmpty() && !normalizedFileName.isEmpty() &&
                      (normalizedLayerName == normalizedFileName ||
                       normalizedLayerName.contains(normalizedFileName) ||
                       normalizedFileName.contains(normalizedLayerName))) {
                    path = candidate;
                    break;
                  }
                }
              }
              if (path.isEmpty()) {
                ++skipped;
                continue;
              }
              const QJsonObject layerJson = layer->toJson();
              QString sourceKey;
              QString oldPath;
              for (const QString &key : sourceKeys) {
                if (!layerJson.contains(key)) continue;
                sourceKey = key;
                oldPath = layerJson.value(key).toString();
                break;
              }
              if (sourceKey.isEmpty()) {
                ++skipped;
                continue;
              }
              const QString suffix = QFileInfo(path).suffix().toLower();
              const QSet<QString> imageExtensions{
                  QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
                  QStringLiteral("bmp"), QStringLiteral("tif"), QStringLiteral("tiff"),
                  QStringLiteral("webp"), QStringLiteral("exr"), QStringLiteral("gif")};
              const QSet<QString> videoExtensions{
                  QStringLiteral("mp4"), QStringLiteral("mov"), QStringLiteral("mkv"),
                  QStringLiteral("avi"), QStringLiteral("webm"), QStringLiteral("m4v"),
                  QStringLiteral("mpg"), QStringLiteral("mpeg"), QStringLiteral("mxf"),
                  QStringLiteral("gif")};
              const QSet<QString> audioExtensions{
                  QStringLiteral("wav"), QStringLiteral("mp3"), QStringLiteral("aac"),
                  QStringLiteral("flac"), QStringLiteral("ogg")};
              const bool compatible =
                  (sourceKey.startsWith(QStringLiteral("image.")) && imageExtensions.contains(suffix)) ||
                  (sourceKey.startsWith(QStringLiteral("video.")) && videoExtensions.contains(suffix)) ||
                  (sourceKey.startsWith(QStringLiteral("audio.")) && audioExtensions.contains(suffix)) ||
                  (sourceKey.startsWith(QStringLiteral("svg.")) && suffix == QStringLiteral("svg")) ||
                  (sourceKey == QStringLiteral("sourcePath"));
              if (!compatible) {
                ++skipped;
                continue;
              }
              if (paths.size() > 1 &&
                  mappingMode == QStringLiteral("Match Layer Name to Filename")) {
                assignedPaths.insert(path);
              }
              QJsonObject before;
              before.insert(QStringLiteral("id"), layer->id().toString());
              before.insert(QStringLiteral("key"), sourceKey);
              before.insert(QStringLiteral("path"), oldPath);
              beforeRecords.append(before);
              QJsonObject after = before;
              after.insert(QStringLiteral("path"), path);
              afterRecords.append(after);
              assignmentPreview.push_back(
                  QStringLiteral("%1  <-  %2")
                      .arg(layer->layerName(), QFileInfo(path).fileName()));
              ++replaced;
            }
            const ArtifactCompositionWeakPtr weakComp(comp);
            const auto restore = [weakComp](const QByteArray &state) {
              const auto targetComp = weakComp.lock();
              if (!targetComp) return false;
              bool allSucceeded = true;
              const QJsonArray records = QJsonDocument::fromJson(state).array();
              for (const auto &value : records) {
                const QJsonObject record = value.toObject();
                const auto layer = targetComp->layerById(
                    LayerID(record.value(QStringLiteral("id")).toString()));
                if (!layer || !layer->setLayerPropertyValue(
                                  record.value(QStringLiteral("key")).toString(),
                                  record.value(QStringLiteral("path")).toString())) {
                  allSucceeded = false;
                  continue;
                }
                layer->changed();
              }
              targetComp->changed();
              return allSucceeded;
            };
            if (!afterRecords.isEmpty()) {
              QString previewText = assignmentPreview.mid(0, 12).join(QStringLiteral("\n"));
              if (assignmentPreview.size() > 12) {
                previewText += QStringLiteral("\n... and %1 more")
                                   .arg(assignmentPreview.size() - 12);
              }
              if (QMessageBox::question(
                      this, QStringLiteral("Confirm Quick Replace"),
                      QStringLiteral("Apply these source replacements?\n\n%1")
                          .arg(previewText)) != QMessageBox::Yes) {
                return;
              }
              const QByteArray beforeState =
                  QJsonDocument(beforeRecords).toJson(QJsonDocument::Compact);
              const QByteArray afterState =
                  QJsonDocument(afterRecords).toJson(QJsonDocument::Compact);
              bool applied = false;
              if (auto* manager = UndoManager::instance()) {
                applied = manager->push(std::make_unique<LayoutSnapshotCommand>(
                    QStringLiteral("Quick Replace Sources"), beforeState,
                    afterState, restore));
              } else {
                applied = restore(afterState);
              }
              if (!applied) {
                QMessageBox::warning(
                    this, QStringLiteral("Quick Replace"),
                    QStringLiteral("The source replacements could not be applied."));
                return;
              }
            }
            QMessageBox::information(
                this, QStringLiteral("Quick Replace"),
                QStringLiteral("Attempted replacement for %1 layer(s). Skipped %2 layer(s).\n"
                               "%3\n"
                               "Transform, timing, masks, effects, and parenting were preserved.")
                    .arg(replaced).arg(skipped)
                    .arg(paths.size() == 1
                             ? QStringLiteral("One source was applied to every compatible layer.")
                             : mappingMode == QStringLiteral("Layer Order")
                                   ? QStringLiteral("Sources were assigned in layer order.")
                                   : QStringLiteral("Sources were matched by layer and filename.")));
          }, true);
      add(QStringLiteral("Auto Precompose Package"),
          [this, service, comp, orderedSelectedLayers]() {
            if (!service || !comp || orderedSelectedLayers.isEmpty()) return;
            bool accepted = false;
            const QString defaultName = orderedSelectedLayers.front()
                ? orderedSelectedLayers.front()->layerName() + QStringLiteral(" Package")
                : QStringLiteral("Precomp Package");
            const QString name = QInputDialog::getText(
                this, QStringLiteral("Auto Precompose Package"),
                QStringLiteral("Composition name"), QLineEdit::Normal,
                defaultName, &accepted).trimmed();
            if (!accepted || name.isEmpty()) return;
            QVector<LayerID> ids;
            for (const auto &layer : orderedSelectedLayers) {
              if (layer && !layer->isLocked()) ids.push_back(layer->id());
            }
            if (ids.isEmpty() || !service->precomposeLayersWithUndo(
                    ids, UniString(name), false, true,
                    PrecomposeMode::MoveSelected)) {
              QMessageBox::warning(this, QStringLiteral("Auto Precompose Package"),
                                   QStringLiteral("Precompose failed."));
            }
          }, true);
    }
    if (selectedCount == 1 && !orderedSelectedLayers.isEmpty()) {
      const auto parametricLayer = ArtifactCore::dynamicPointerCast<ArtifactParametricCompositionLayer>(
          orderedSelectedLayers.front());
      if (parametricLayer && parametricLayer->definition() &&
          !parametricLayer->definition()->publishedControls().isEmpty()) {
        add(QStringLiteral("Published Controls: Edit Override..."),
            [this, parametricLayer]() {
              const auto definition = parametricLayer->definition();
              if (!definition) return;
              QStringList labels;
              for (const auto &control : definition->publishedControls()) {
                labels.push_back(control.displayName.trimmed().isEmpty()
                                     ? control.controlId : control.displayName);
              }
              bool accepted = false;
              const QString selected = QInputDialog::getItem(
                  this, QStringLiteral("Published Controls"),
                  QStringLiteral("Control"), labels, 0, false, &accepted);
              const int index = labels.indexOf(selected);
              if (!accepted || index < 0) return;
              const auto control = definition->publishedControls().at(index);
              const QString valueText = QInputDialog::getText(
                  this, QStringLiteral("Published Controls"),
                  selected, QLineEdit::Normal,
                  control.defaultValue.toString(), &accepted);
              if (!accepted) return;
              QVariant value = valueText;
              if (control.defaultValue.metaType().id() == QMetaType::Bool) {
                value = QVariant(valueText.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0 ||
                                 valueText == QStringLiteral("1"));
              } else if (control.defaultValue.canConvert<double>()) {
                bool numeric = false;
                const double number = valueText.toDouble(&numeric);
                if (numeric) value = number;
              }
              parametricLayer->setPublishedControlOverride(control.controlId, value);
              parametricLayer->changed();
            }, true);
      }
    }
    if (comp && !comp->responsiveLayoutVariants().isEmpty()) {
      add(QStringLiteral("Responsive Preview Matrix..."), [this, comp]() {
        const auto variants = comp->responsiveLayoutVariants();
        QStringList labels;
        for (const auto &variant : variants) {
          labels.push_back(QStringLiteral("%1 — %2x%3")
                               .arg(variant.displayName.trimmed().isEmpty()
                                        ? variant.variantId : variant.displayName)
                               .arg(variant.baseSize.width())
                               .arg(variant.baseSize.height()));
        }
        bool accepted = false;
        const QString selected = QInputDialog::getItem(
            this, QStringLiteral("Responsive Preview Matrix"),
            QStringLiteral("Preview variant"), labels, 0, false, &accepted);
        const int index = labels.indexOf(selected);
        if (!accepted || index < 0) return;
        comp->setActiveResponsiveLayoutVariantId(variants.at(index).variantId);
      }, true);
    }
    const QStringList pinnableCommands = items;
    add(QStringLiteral("Palette: Pin or Unpin Command..."),
        [this, pinnableCommands]() {
          if (pinnableCommands.isEmpty()) return;
          auto& config = ArtifactCore::LayeredConfigStore::instance();
          QStringList favorites = config.value(
              QStringLiteral("automation/favoriteCommands")).toStringList();
          QStringList choices;
          choices.reserve(pinnableCommands.size());
          for (const QString &command : pinnableCommands) {
            choices.push_back(QStringLiteral("%1 %2")
                                  .arg(favorites.contains(command)
                                           ? QStringLiteral("[Pinned]")
                                           : QStringLiteral("[ ]"),
                                       command));
          }
          bool accepted = false;
          const QString selected = QInputDialog::getItem(
              this, QStringLiteral("Command Palette Favorites"),
              QStringLiteral("Toggle command"), choices, 0, false, &accepted);
          const int index = choices.indexOf(selected);
          if (!accepted || index < 0) return;
          const QString command = pinnableCommands.at(index);
          if (favorites.contains(command)) favorites.removeAll(command);
          else favorites.prepend(command);
          config.setValue(QStringLiteral("automation/favoriteCommands"), favorites);
        });
    add(QStringLiteral("Palette: Reset Usage Ranking"), [this]() {
      if (QMessageBox::question(
              this, QStringLiteral("Reset Command Ranking"),
              QStringLiteral("Clear command usage and recent-command history?"))
          != QMessageBox::Yes) return;
      auto& config = ArtifactCore::LayeredConfigStore::instance();
      for (const auto& key : config.allKeys()) {
        if (key.startsWith(QStringLiteral("automation/commandUsage/"))) {
          config.removeValue(ArtifactCore::ConfigLayer::Project, key.toStdString());
          config.removeValue(ArtifactCore::ConfigLayer::User, key.toStdString());
        }
      }
      config.removeValue(ArtifactCore::ConfigLayer::Project,
                         "automation/recentCommands");
      config.removeValue(ArtifactCore::ConfigLayer::User,
                         "automation/recentCommands");
    });

    QVector<int> rankedIndices;
    rankedIndices.reserve(items.size());
    for (int i = 0; i < items.size(); ++i) rankedIndices.push_back(i);
    auto& usageSettings = ArtifactCore::LayeredConfigStore::instance();
    const QStringList recentCommands = usageSettings.value(
        QStringLiteral("automation/recentCommands")).toStringList();
    const QStringList favoriteCommands = usageSettings.value(
        QStringLiteral("automation/favoriteCommands")).toStringList();
    const auto commandScore = [&](const QString &label) {
      const QString usageKey = QStringLiteral("automation/commandUsage/%1")
                                   .arg(QString::number(static_cast<qulonglong>(qHash(label)), 16));
      const int usage = usageSettings.value(usageKey, 0).toInt();
      const int recentIndex = recentCommands.indexOf(label);
      const int recentBoost = recentIndex >= 0 ? std::max(0, 12 - recentIndex) : 0;
      const int favoriteBoost = favoriteCommands.contains(label) ? 1000000 : 0;
      return favoriteBoost + usage * 100 + recentBoost;
    };
    std::stable_sort(rankedIndices.begin(), rankedIndices.end(),
                     [&](int lhs, int rhs) {
                       return commandScore(items.at(lhs)) > commandScore(items.at(rhs));
                     });
    QStringList rankedItems;
    QVector<std::function<void()>> rankedActions;
    rankedItems.reserve(items.size());
    rankedActions.reserve(actions.size());
    for (const int index : rankedIndices) {
      rankedItems.push_back(items.at(index));
      rankedActions.push_back(actions.at(index));
    }
    viewportOverlayActions_ = rankedActions;
    controller_->showCommandPaletteOverlay(QString(), rankedItems);
  }

  void showViewportContextMenu(const QPointF &viewportPos) {
    if (!controller_) {
      return;
    }

    QStringList items;
    QVector<std::function<void()>> actions;
    QVector<bool> enabledStates;
    const auto add = [&](const QString &label, std::function<void()> action,
                         bool enabled = true) {
      items.push_back(label);
      actions.push_back(std::move(action));
      enabledStates.push_back(enabled);
    };
    const auto addSeparator = [&]() {
      items.push_back(QString());
      actions.push_back([]() {});
      enabledStates.push_back(false);
    };
    const auto toggleLabel = [](const QString &label, bool checked) {
      return QStringLiteral("%1  %2")
          .arg(checked ? QStringLiteral("\u2713") : QStringLiteral(" "), label);
    };

    const LayerID layerId = controller_->layerAtViewportPos(
        ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
            viewportPos));
    const auto comp = currentComposition();
    const auto layer = (!layerId.isNil() && comp)
                           ? comp->layerById(layerId)
                           : ArtifactAbstractLayerPtr{};
    add(QStringLiteral("Select Under Cursor"),
        [this, layer]() {
          if (!layer) {
            return;
          }
          if (auto *selection = ArtifactLayerSelectionManager::instance()) {
            selection->selectLayer(layer);
          }
          if (controller_) {
            controller_->setSelectedLayerId(layer->id());
            controller_->markRenderDirty();
          }
        },
        static_cast<bool>(layer));
    add(QStringLiteral("Frame Selection"),
        [this]() { controller_->focusSelectedLayer(); },
        !controller_->selectedLayerId().isNil());
    addSeparator();
    add(QStringLiteral("Fit View"), [this]() { controller_->zoomFit(); });
    add(QStringLiteral("100%"), [this]() { controller_->zoom100(); });
    add(QStringLiteral("Reset View"), [this]() { controller_->resetView(); });
    addSeparator();
    add(toggleLabel(QStringLiteral("Grid"), controller_->isShowGrid()),
        [this]() {
          const bool next = !controller_->isShowGrid();
          controller_->setShowGrid(next);
          if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
            settings->setCompositionShowGrid(next);
          }
        });
    add(toggleLabel(QStringLiteral("Guides"), controller_->isShowGuides()),
        [this]() {
          const bool next = !controller_->isShowGuides();
          controller_->setShowGuides(next);
          if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
            settings->setCompositionShowGuides(next);
          }
        });
    add(toggleLabel(QStringLiteral("Safe Area"),
                    controller_->isShowSafeMargins()),
        [this]() {
          const bool next = !controller_->isShowSafeMargins();
          controller_->setShowSafeMargins(next);
          if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
            settings->setCompositionShowSafeMargins(next);
          }
        });
    addSeparator();
    // Project guides are only authorable from the viewport, so the right-click
    // menu is the entry point. Dragging from the ruler is still open.
    add(QStringLiteral("Add Vertical Guide Here"), [this, viewportPos]() {
      controller_->addProjectGuideAtViewportPos(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(viewportPos),
          GuideOrientation::Vertical);
    });
    add(QStringLiteral("Add Horizontal Guide Here"), [this, viewportPos]() {
      controller_->addProjectGuideAtViewportPos(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(viewportPos),
          GuideOrientation::Horizontal);
    });
    add(QStringLiteral("Remove Nearest Vertical Guide"), [this, viewportPos]() {
      controller_->removeProjectGuideAtViewportPos(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(viewportPos),
          GuideOrientation::Vertical);
    });
    add(QStringLiteral("Remove Nearest Horizontal Guide"), [this, viewportPos]() {
      controller_->removeProjectGuideAtViewportPos(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(viewportPos),
          GuideOrientation::Horizontal);
    });
    add(QStringLiteral("Clear All Project Guides"),
        [this]() { controller_->clearProjectGuides(); });
    addSeparator();
    add(QStringLiteral("Snapshot"),
        [this]() { saveCurrentFrame(controller_); });
    add(QStringLiteral("More Viewport Actions\u2026"),
        [this, viewportPos]() { showViewportDetailedContextMenu(viewportPos); });

    // A selected 2D deformer control exposes its kinds here. The viewport
    // context menu is a flat list, so each kind is its own row and the active
    // one is check-marked instead of living in a nested submenu.
    auto *puppetMenu = ArtifactApplicationManager::instance()
                           ? ArtifactApplicationManager::instance()->puppetTool()
                           : nullptr;
    const QString selectedDeformerPin =
        puppetMenu ? puppetMenu->selectedPinId() : QString();
    if (puppetMenu && !selectedDeformerPin.isEmpty() &&
        puppetMenu->pinTypeFor(selectedDeformerPin) < 4) {
      addSeparator();
      const int currentType = puppetMenu->pinTypeFor(selectedDeformerPin);
      struct PinKindRow {
        int type;
        const char *label;
      };
      static constexpr PinKindRow kPinKinds[] = {
          {0, "Position Pin"}, {1, "Starch Pin"},
          {2, "Bend Pin"},    {3, "Overlap Pin"}};
      for (const PinKindRow &row : kPinKinds) {
        const int kind = row.type;
        add(toggleLabel(QString::fromLatin1(row.label), currentType == kind),
            [this, kind]() {
              if (controller_) controller_->setSelectedPuppetPinType(kind);
            },
            true);
      }
      addSeparator();
      add(QStringLiteral("Delete Deformer Control"),
          [this]() {
            if (controller_) controller_->deleteSelectedPuppetPin();
          },
          true);
    }

    viewportOverlayActions_ = actions;
    viewportOverlayEnabledStates_ = enabledStates;
    controller_->showContextMenuOverlay(
        ArtifactCore::Coordinates::screenLogicalPointFromQPointF(viewportPos),
        items, QStringLiteral("VIEWPORT"), QString(), enabledStates);
  }

  void showViewportDetailedContextMenu(const QPointF &viewportPos) {
    if (!controller_) {
      return;
    }
    QStringList items;
    QVector<std::function<void()>> actions;
    QVector<bool> enabledStates;
    QString title;
    QString subtitle;
    const auto add = [&](const QString &label, std::function<void()> action,
                         bool enabled = true) {
      items.push_back(label);
      actions.push_back(std::move(action));
      enabledStates.push_back(enabled);
    };
    const auto addSeparator = [&]() {
      if (!items.isEmpty() && !items.last().trimmed().isEmpty()) {
        items.push_back(QString());
        actions.push_back([]() {});
        enabledStates.push_back(false);
      }
    };
    const auto toggleLabel = [](const QString &label, bool checked) {
      return QStringLiteral("%1  %2")
          .arg(checked ? QStringLiteral("\u2713") : QStringLiteral(" "), label);
    };

    const LayerID layerId = controller_->layerAtViewportPos(
        ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
            viewportPos));
    const auto comp = currentComposition();
    const auto layer =
        (!layerId.isNil() && comp) ? comp->layerById(layerId)
                                   : ArtifactAbstractLayerPtr{};
    auto *svc = ArtifactProjectService::instance();
    auto *selection = ArtifactLayerSelectionManager::instance();
    const int selectedCount =
        selection ? static_cast<int>(selection->selectedLayers().size()) : 0;
    const bool clipboardHasLayerData =
        ArtifactCore::ClipboardManager::instance().hasLayerData();
    const auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
    const bool eraserToolActive = toolManager &&
                                  toolManager->activeTool() == ToolType::Eraser;
    const auto paintLayer = layer
                                ? ArtifactCore::dynamicPointerCast<ArtifactPaintLayer>(layer)
                                : ArtifactCore::SharedPtr<ArtifactPaintLayer>{};
    const auto appendEffectControls = [&](const auto &effects,
                                          const bool compositionEffectTarget) {
      for (const auto &effect : effects) {
        if (!effect) continue;
        const bool effectEnabled = effect->isEnabled();
        const auto properties = effect->editableProperties();
        const auto findProperty = [&properties](const QString &name) {
          const auto found = std::find_if(
              properties.begin(), properties.end(), [&name](const auto &property) {
                return property && property->getName().compare(
                    name, Qt::CaseInsensitive) == 0;
              });
          if (found != properties.end()) return *found;
          return ArtifactCore::SharedPtr<ArtifactCore::AbstractProperty>{};
        };
        const auto effectTargetIsCurrent =
            [this, comp, layer, effect, compositionEffectTarget]() {
          if (!comp || currentComposition() != comp) return false;
          if (compositionEffectTarget) {
            const auto compositionEffects = comp->getEffects();
            return std::find(compositionEffects.begin(), compositionEffects.end(),
                             effect) != compositionEffects.end();
          }
          return layer && comp->layerById(layer->id()) == layer &&
              layer->getEffect(effect->effectID()) == effect;
        };
        const auto commitEffectProperty =
            [layer, effect, compositionEffectTarget](
                const QString &propertyName, const QVariant &value) {
          if (auto *service = ArtifactEffectService::instance()) {
            if (compositionEffectTarget) {
              service->setCompositionEffectProperty(
                  effect->effectID().toQString(), propertyName, value);
            } else if (layer) {
              service->setEffectProperty(
                  layer->id(), effect->effectID().toQString(),
                  propertyName, value);
            }
          }
        };
        bool effectHasControls = false;
        const auto addEffectControl =
            [&](const EffectScalarGizmoParameter &parameter,
                const QString &propertyLabel) {
          const auto property = findProperty(parameter.editablePropertyName);
          if (!property || property->hasKeyFrames() || property->hasExpression() ||
              property->hasEnvelopes()) {
            return;
          }
          const auto propertyType = property->getType();
          if (propertyType != ArtifactCore::PropertyType::Float &&
              propertyType != ArtifactCore::PropertyType::Integer) {
            return;
          }
          if (!std::isfinite(parameter.minimum) ||
              !std::isfinite(parameter.maximum) ||
              !std::isfinite(parameter.step) ||
              !std::isfinite(parameter.unitsPerScreenPixel) ||
              !std::isfinite(parameter.displayScale) ||
              parameter.minimum > parameter.maximum || parameter.step <= 0.0 ||
              parameter.unitsPerScreenPixel == 0.0 ||
              parameter.displayScale == 0.0) {
            return;
          }
          if (propertyType == ArtifactCore::PropertyType::Integer &&
              (parameter.minimum < std::numeric_limits<int>::lowest() ||
               parameter.maximum > std::numeric_limits<int>::max() ||
               std::trunc(parameter.minimum) != parameter.minimum ||
               std::trunc(parameter.maximum) != parameter.maximum ||
               parameter.step < 1.0 || std::trunc(parameter.step) != parameter.step)) {
            return;
          }
          const QVariant initialValue = property->getValue();
          bool currentValueIsNumeric = false;
          const double currentValue = initialValue.toDouble(&currentValueIsNumeric);
          const double displayValue = currentValue * parameter.displayScale;
          if (!currentValueIsNumeric || !std::isfinite(currentValue) ||
              !std::isfinite(displayValue)) {
            return;
          }
          const QString currentValueText = locale().toString(displayValue, 'g', 12);
          const QString formattedCurrentValue = parameter.displayUnit.isEmpty()
              ? currentValueText
              : QStringLiteral("%1 %2").arg(currentValueText,
                                            parameter.displayUnit);
          const auto choiceCount = static_cast<std::size_t>(parameter.choiceCount);
          constexpr std::size_t choiceCapacity = 10;
          std::array<QString, choiceCapacity> localizedChoiceLabels{};
          bool hasNamedChoices = choiceCount >= 2 && choiceCount <= choiceCapacity;
          if (hasNamedChoices) {
            const double expectedMaximum = parameter.minimum +
                static_cast<double>(choiceCount - 1) * parameter.step;
            const double maximumTolerance = parameter.step * 1e-6;
            hasNamedChoices = std::isfinite(expectedMaximum) &&
                std::abs(expectedMaximum - parameter.maximum) <= maximumTolerance;
            for (std::size_t choiceIndex = 0;
                 hasNamedChoices && choiceIndex < choiceCount; ++choiceIndex) {
              const QString choiceTranslationKey = parameter.id +
                  QStringLiteral(".choice.") +
                  QString::number(static_cast<int>(choiceIndex));
              localizedChoiceLabels[choiceIndex] =
                  TranslationManager::instance().tr(choiceTranslationKey);
              hasNamedChoices = !localizedChoiceLabels[choiceIndex].trimmed().isEmpty() &&
                  localizedChoiceLabels[choiceIndex] != choiceTranslationKey;
            }
          }
          if (hasNamedChoices) {
            if (!effectHasControls) {
              addSeparator();
              effectHasControls = true;
            }
            const QString effectName = effect->displayName().toQString();
            for (std::size_t choiceIndex = 0;
                 choiceIndex < choiceCount; ++choiceIndex) {
              const double choiceValue = parameter.minimum +
                  static_cast<double>(choiceIndex) * parameter.step;
              const bool selected = std::abs(currentValue - choiceValue) <=
                  parameter.step * 1e-6;
              const QVariant targetValue = propertyType == ArtifactCore::PropertyType::Integer
                  ? QVariant(static_cast<int>(choiceValue))
                  : QVariant(choiceValue);
              const QString choicePropertyLabelKey = parameter.id +
                  QStringLiteral(".label");
              const QString localizedChoicePropertyLabel =
                  TranslationManager::instance().tr(choicePropertyLabelKey,
                                                    propertyLabel);
              const QString choiceText = TranslationManager::instance().tr(
                  QStringLiteral("viewport.effect_choice.option_label"),
                  QStringLiteral("%1 (%2)"))
                  .arg(localizedChoiceLabels[choiceIndex],
                       locale().toString(choiceValue, 'g', 12));
              const QString actionLabel = TranslationManager::instance().tr(
                  QStringLiteral("viewport.effect_choice.action_label"),
                  QStringLiteral("%1 · %2: %3"))
                  .arg(effectName, localizedChoicePropertyLabel, choiceText);
              add(toggleLabel(actionLabel, selected),
                  [this, effect, property, initialValue, targetValue,
                   effectTargetIsCurrent, commitEffectProperty,
                   propertyName = parameter.editablePropertyName]() {
                    finishEffectDrag(false);
                    const auto currentProperty = effect->editableProperty(propertyName);
                    if (!currentProperty || currentProperty != property ||
                        currentProperty->getValue() != initialValue ||
                        currentProperty->hasKeyFrames() ||
                        currentProperty->hasExpression() ||
                        currentProperty->hasEnvelopes() || !effect->isEnabled() ||
                        !effectTargetIsCurrent()) {
                      return;
                    }
                    commitEffectProperty(propertyName, targetValue);
                  });
            }
            return;
          }
          const bool isBinaryChoice = parameter.step == 1.0 &&
              parameter.maximum - parameter.minimum == 1.0 &&
              (currentValue == parameter.minimum ||
               currentValue == parameter.maximum);
          if (isBinaryChoice) {
            if (!effectHasControls) {
              addSeparator();
              effectHasControls = true;
            }
            const bool isMaximumSelected = currentValue == parameter.maximum;
            const QVariant alternateValue = propertyType == ArtifactCore::PropertyType::Integer
                ? QVariant(static_cast<int>(isMaximumSelected
                                                ? parameter.minimum
                                                : parameter.maximum))
                : QVariant(isMaximumSelected ? parameter.minimum
                                             : parameter.maximum);
            const QString choiceLabel = tr("%1 · %2 (%3)")
                .arg(effect->displayName().toQString(), propertyLabel,
                     formattedCurrentValue);
            add(toggleLabel(choiceLabel, isMaximumSelected),
                [this, effect, property, initialValue, alternateValue,
                 effectTargetIsCurrent, commitEffectProperty,
                 propertyName = parameter.editablePropertyName]() {
                  finishEffectDrag(false);
                  const auto currentProperty = effect->editableProperty(propertyName);
                  if (!currentProperty || currentProperty != property ||
                      currentProperty->getValue() != initialValue ||
                      currentProperty->hasKeyFrames() ||
                      currentProperty->hasExpression() ||
                      currentProperty->hasEnvelopes() || !effect->isEnabled() ||
                      !effectTargetIsCurrent()) {
                    return;
                  }
                  commitEffectProperty(propertyName, alternateValue);
                });
            return;
          }
          const QString actionLabel = tr("Drag %1 · %2 (%3)")
              .arg(effect->displayName().toQString(), propertyLabel,
                   formattedCurrentValue);
          if (!effectHasControls) {
            addSeparator();
            effectHasControls = true;
          }
          add(actionLabel,
              [this, comp, layer, effect, viewportPos, parameter, propertyLabel,
               compositionEffectTarget, effectTargetIsCurrent]() {
                finishEffectDrag(false);
                if (!effectTargetIsCurrent()) return;
                const auto property = effect->editableProperty(
                    parameter.editablePropertyName);
                if (!property || property->hasKeyFrames() ||
                    property->hasExpression() || property->hasEnvelopes()) return;
                effectDrag_ = EffectDrag{comp, layer, effect,
                                         compositionEffectTarget, parameter,
                                         effect->effectID(),
                                         ArtifactCore::UniString::fromQString(
                                             parameter.editablePropertyName)};
                if (!effectDragHandle_) {
                  effectDragHandle_ = new QLabel(this);
                  effectDragHandle_->setTextFormat(Qt::PlainText);
                  effectDragHandle_->setMargin(6);
                  effectDragHandle_->setFrameStyle(QFrame::StyledPanel);
                  effectDragHandle_->setAutoFillBackground(true);
                  effectDragHandle_->setAttribute(Qt::WA_TransparentForMouseEvents);
                }
                effectDrag_->label = tr("← %1 · %2 → · Shift × 0.1 / Ctrl × 10")
                    .arg(effect->displayName().toQString(), propertyLabel);
                updateEffectDragHandle(property->getValue());
                effectDragHandle_->move(
                    std::clamp(qRound(viewportPos.x()), 0,
                               std::max(0, width() - effectDragHandle_->width())),
                    std::clamp(qRound(viewportPos.y()), 0,
                               std::max(0, height() - effectDragHandle_->height())));
                effectDragHandle_->raise();
                effectDragHandle_->show();
              });
        };

        bool hasEffectSpecificDescriptor = false;
        for (unsigned int index = 0;; ++index) {
          const auto parameter = effect->scalarGizmoParameter(index);
          if (!parameter) break;
          if (!effectEnabled) continue;
          if (index > 0) hasEffectSpecificDescriptor = true;
          const auto property = findProperty(parameter->editablePropertyName);
          if (!property) continue;
          const auto metadata = property->metadata();
          const QString propertyLabel =
              parameter->id == QStringLiteral("effect.common.mix")
                  ? tr("Effect Mix")
                  : metadata.displayLabel.isEmpty()
                      ? parameter->editablePropertyName
                      : metadata.displayLabel;
          const QString localizedPropertyLabel = TranslationManager::instance().tr(
              parameter->id + QStringLiteral(".label"), propertyLabel);
          addEffectControl(*parameter, localizedPropertyLabel);
        }

        for (unsigned int index = 0;; ++index) {
          const auto parameter = effect->viewportToggleParameter(index);
          if (!parameter) break;
          const auto property = findProperty(parameter->editablePropertyName);
          if (!property ||
              property->getType() != ArtifactCore::PropertyType::Boolean ||
              property->hasKeyFrames() || property->hasExpression() ||
              property->hasEnvelopes()) {
            continue;
          }
          const bool isEffectEnabledToggle =
              parameter->id == QStringLiteral("effect.common.enabled");
          if (!isEffectEnabledToggle && !effectEnabled) continue;
          const QVariant initialValue = property->getValue();
          if (!initialValue.isValid()) continue;
          if (!effectHasControls) {
            addSeparator();
            effectHasControls = true;
          }

          const auto metadata = property->metadata();
          const QString effectName = effect->displayName().toQString();
          const QString propertyLabel = metadata.displayLabel.isEmpty()
              ? parameter->editablePropertyName : metadata.displayLabel;
          const QString localizedPropertyLabel = TranslationManager::instance().tr(
              parameter->id + QStringLiteral(".label"), propertyLabel);
          add(toggleLabel(tr("%1 · %2").arg(effectName, localizedPropertyLabel),
                          initialValue.toBool()),
              [this, effect, property, propertyName =
                   parameter->editablePropertyName, initialValue,
               isEffectEnabledToggle, effectTargetIsCurrent,
               commitEffectProperty]() {
                finishEffectDrag(false);
                const auto currentProperty = effect->editableProperty(propertyName);
                if (!currentProperty || currentProperty != property ||
                    currentProperty->getValue() != initialValue ||
                    currentProperty->hasKeyFrames() ||
                    currentProperty->hasExpression() ||
                    currentProperty->hasEnvelopes() ||
                    (!isEffectEnabledToggle && !effect->isEnabled()) ||
                    !effectTargetIsCurrent()) {
                  return;
                }
                commitEffectProperty(
                    propertyName, QVariant(!initialValue.toBool()));
              });
        }

        if (effectEnabled) {
          const QString overscanPropertyName = QStringLiteral("Allow Overscan");
          const auto overscanProperty = findProperty(overscanPropertyName);
          if (overscanProperty &&
              overscanProperty->getType() == ArtifactCore::PropertyType::Boolean &&
              !overscanProperty->hasKeyFrames() &&
              !overscanProperty->hasExpression() &&
              !overscanProperty->hasEnvelopes()) {
            const QVariant initialOverscanValue = overscanProperty->getValue();
            if (initialOverscanValue.isValid()) {
              const QString overscanLabel = TranslationManager::instance().tr(
                  QStringLiteral("effect.common.allow_overscan.label"),
                  overscanPropertyName);
              add(toggleLabel(tr("%1 · %2").arg(effect->displayName().toQString(),
                                                 overscanLabel),
                              initialOverscanValue.toBool()),
                  [this, effect, overscanProperty, overscanPropertyName,
                   initialOverscanValue, effectTargetIsCurrent,
                   commitEffectProperty]() {
                    finishEffectDrag(false);
                    const auto currentProperty =
                        effect->editableProperty(overscanPropertyName);
                    if (!currentProperty || currentProperty != overscanProperty ||
                        currentProperty->getValue() != initialOverscanValue ||
                        currentProperty->hasKeyFrames() ||
                        currentProperty->hasExpression() ||
                        currentProperty->hasEnvelopes() || !effect->isEnabled() ||
                        !effectTargetIsCurrent()) {
                      return;
                    }
                    commitEffectProperty(
                        overscanPropertyName,
                        QVariant(!initialOverscanValue.toBool()));
                  });
            }
          }
        }

        if (hasEffectSpecificDescriptor) {
          for (const auto &property : properties) {
            if (!property || property->getType() != ArtifactCore::PropertyType::Float ||
                property->hasKeyFrames() || property->hasExpression() ||
                property->hasEnvelopes()) {
              continue;
            }

            const QString propertyName = property->getName();
            bool hasExplicitControl = false;
            for (unsigned int index = 0;; ++index) {
              const auto parameter = effect->scalarGizmoParameter(index);
              if (!parameter) break;
              if (parameter->editablePropertyName.compare(
                      propertyName, Qt::CaseInsensitive) == 0) {
                hasExplicitControl = true;
                break;
              }
            }
            if (hasExplicitControl) continue;

            const auto metadata = property->metadata();
            const QVariant minimumValue = metadata.hardMin.isValid()
                ? metadata.hardMin : property->getMinValue();
            const QVariant maximumValue = metadata.hardMax.isValid()
                ? metadata.hardMax : property->getMaxValue();
            bool minimumIsNumeric = false;
            bool maximumIsNumeric = false;
            const double minimum = minimumValue.toDouble(&minimumIsNumeric);
            const double maximum = maximumValue.toDouble(&maximumIsNumeric);
            const double hardRange = maximum - minimum;
            if (!minimumIsNumeric || !maximumIsNumeric ||
                !std::isfinite(minimum) || !std::isfinite(maximum) ||
                !std::isfinite(hardRange) || hardRange <= 0.0) {
              continue;
            }

            double dragMinimum = minimum;
            double dragMaximum = maximum;
            bool softMinimumIsNumeric = false;
            bool softMaximumIsNumeric = false;
            const double softMinimum = metadata.softMin.toDouble(&softMinimumIsNumeric);
            const double softMaximum = metadata.softMax.toDouble(&softMaximumIsNumeric);
            if (softMinimumIsNumeric && softMaximumIsNumeric &&
                std::isfinite(softMinimum) && std::isfinite(softMaximum)) {
              const double boundedSoftMinimum = std::clamp(softMinimum, minimum, maximum);
              const double boundedSoftMaximum = std::clamp(softMaximum, minimum, maximum);
              if (boundedSoftMinimum < boundedSoftMaximum) {
                dragMinimum = boundedSoftMinimum;
                dragMaximum = boundedSoftMaximum;
              }
            }

            bool stepIsNumeric = false;
            double step = metadata.step.toDouble(&stepIsNumeric);
            if (!stepIsNumeric || !std::isfinite(step) || step <= 0.0) {
              step = hardRange / 1000.0;
            }
            const double dragSpan = dragMaximum - dragMinimum;
            if (!std::isfinite(dragSpan) || dragSpan <= 0.0 ||
                !std::isfinite(step) || step <= 0.0) {
              continue;
            }

            const double displayScale = metadata.unit == QStringLiteral("%") &&
                    minimum >= -1.0 && maximum <= 1.0
                ? 100.0 : 1.0;
            const EffectScalarGizmoParameter parameter{
                QStringLiteral("effect.property.%1.%2")
                    .arg(effect->effectID().toQString(), propertyName),
                propertyName, minimum, maximum, step, dragSpan / 400.0,
                displayScale, metadata.unit};
            const QString propertyLabel = metadata.displayLabel.isEmpty()
                ? propertyName : metadata.displayLabel;
            addEffectControl(parameter, propertyLabel);
          }

          for (const auto &property : properties) {
            if (!property || property->getType() != ArtifactCore::PropertyType::Color ||
                property->hasKeyFrames() || property->hasExpression() ||
                property->hasEnvelopes()) {
              continue;
            }
            const QVariant initialValue = property->getValue();
            const QColor initialColor = property->getColorValue();
            if (!initialColor.isValid()) continue;

            const auto metadata = property->metadata();
            const QString propertyName = property->getName();
            const QString propertyLabel = metadata.displayLabel.isEmpty()
                ? propertyName : metadata.displayLabel;
            const QString effectName = effect->displayName().toQString();
            add(tr("Edit %1 · %2 (%3)")
                    .arg(effectName, propertyLabel,
                         initialColor.name(QColor::HexArgb)),
                [this, effect, property, propertyName, propertyLabel,
                 effectName, initialValue, initialColor, effectTargetIsCurrent,
                 commitEffectProperty]() {
                  finishEffectDrag(false);
                  if (!effect->isEnabled() || !effectTargetIsCurrent()) {
                    return;
                  }
                  const auto currentProperty = effect->editableProperty(propertyName);
                  if (!currentProperty || currentProperty != property ||
                      currentProperty->getValue() != initialValue ||
                      currentProperty->hasKeyFrames() ||
                      currentProperty->hasExpression() ||
                      currentProperty->hasEnvelopes()) {
                    return;
                  }

                  const ArtifactCore::FloatColor pickerInitialColor(
                      initialColor.redF(), initialColor.greenF(),
                      initialColor.blueF(), initialColor.alphaF());
                  ArtifactWidgets::FloatColorPicker picker(this);
                  picker.setWindowTitle(tr("%1 · %2")
                                            .arg(effectName, propertyLabel));
                  picker.setColor(pickerInitialColor);
                  picker.setInitialColor(pickerInitialColor);
                  Artifact::configureFloatColorPicker(
                      &picker, Artifact::ColorSelectionPurpose::Edit);
                  if (picker.exec() != QDialog::Accepted) return;

                  const ArtifactCore::FloatColor selected = picker.getColor();
                  const QVariant selectedValue = QVariant::fromValue(
                      QColor::fromRgbF(selected.r(), selected.g(),
                                       selected.b(), selected.a()));
                  const auto finalProperty = effect->editableProperty(propertyName);
                  if (!finalProperty || finalProperty != property ||
                      finalProperty->getValue() != initialValue ||
                      finalProperty->hasKeyFrames() ||
                      finalProperty->hasExpression() ||
                      finalProperty->hasEnvelopes() ||
                      !effect->isEnabled() || !effectTargetIsCurrent()) {
                    return;
                  }
                  commitEffectProperty(propertyName, selectedValue);
                });
          }
        }

        if (effectHasControls) {
          addSeparator();
        }
      }
    };
    if (layer) {
      appendEffectControls(layer->getEffects(), false);
    } else if (comp) {
      appendEffectControls(comp->getEffects(), true);
    }
    if (layer && comp && ArtifactRenderQueueService::instance()) {
      addSeparator();
      const auto addLayerRenderQueueAction =
          [this, layer, comp, &add](const QString &label, const int frameRangeMode) {
        add(label, [this, layer, comp, frameRangeMode]() {
            auto *renderQueue = ArtifactRenderQueueService::instance();
            if (!renderQueue || !layer || !comp) {
              return;
            }
            renderQueue->addRenderQueueForComposition(
                comp->id(), comp->settings().compositionName().toQString());
            const int jobIndex = renderQueue->jobCount() - 1;
            if (jobIndex < 0) {
              return;
            }
            QVariantMap selective = renderQueue->jobSelectiveSettingsAt(jobIndex);
            selective.insert(QStringLiteral("layerFilterMode"), 4);
            selective.insert(QStringLiteral("layerWhitelist"),
                             QStringList{layer->id().toString()});
            selective.insert(QStringLiteral("layerBlacklist"), QStringList{});
            selective.insert(QStringLiteral("frameRangeMode"), frameRangeMode);
            if (frameRangeMode == 4) {
              const int frame = static_cast<int>(comp->framePosition().framePosition());
              renderQueue->setJobFrameRangeAt(jobIndex, frame, frame);
            } else if (frameRangeMode == 1) {
              const auto range = comp->workAreaRange();
              renderQueue->setJobFrameRangeAt(
                  jobIndex, static_cast<int>(range.start()),
                  static_cast<int>(range.end()));
            }
            renderQueue->setJobSelectiveSettingsAt(jobIndex, selective);
            if (controller_) {
              controller_->setInfoOverlayText(
                  QStringLiteral("Render Queue"),
                  QStringLiteral("Selected layer queued for rendering"));
            }
          });
      };
      addLayerRenderQueueAction(QStringLiteral("このレイヤーだけをレンダーキューに追加"), 0);
      addLayerRenderQueueAction(QStringLiteral("このレイヤーを現在フレームだけレンダー"), 4);
      addLayerRenderQueueAction(QStringLiteral("このレイヤーをワークエリアだけレンダー"), 1);
    }
    if (eraserToolActive && paintLayer) {
      addSeparator();
      add(QStringLiteral("Paintレイヤー全体を消去…"),
          [this, paintLayer, comp]() {
            QWidget *parent = this;
            const auto answer = QMessageBox::question(
                parent, QStringLiteral("Paintレイヤーを消去"),
                QStringLiteral("このPaintレイヤーの全フレームを消去しますか？"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (answer != QMessageBox::Yes || !paintLayer) {
              return;
            }
            paintLayer->clearAllFrames();
            if (comp) {
              ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
                  LayerChangedEvent{comp->id().toString(), paintLayer->id().toString(),
                                    LayerChangedEvent::ChangeType::Modified});
            }
            if (controller_) {
              controller_->markRenderDirty();
              controller_->setInfoOverlayText(
                  QStringLiteral("Eraser"),
                  QStringLiteral("All Paint frames cleared"));
            }
          });
    }
    const auto rigLayer = layer
                              ? dynamic_cast<ArtifactAbstract2DLayer *>(layer.get())
                              : nullptr;
    const bool hasRig = rigLayer &&
                        (rigLayer->rig2D().rootBone() != nullptr ||
                         !rigLayer->rig2D().controls().isEmpty() ||
                         rigLayer->rig2D().skinMesh() != nullptr);
    if (hasRig) {
      addSeparator();
      add(QStringLiteral("Rig Overlay: %1")
              .arg(controller_->isShowRigOverlay()
                       ? QStringLiteral("Hide")
                       : QStringLiteral("Show")),
          [this]() {
            if (!controller_) {
              return;
            }
            controller_->setShowRigOverlay(!controller_->isShowRigOverlay());
            controller_->setInfoOverlayText(
                QStringLiteral("Rig Overlay"),
                controller_->isShowRigOverlay()
                    ? QStringLiteral("Bones, controls and mesh overlay enabled")
                    : QStringLiteral("Rig overlay hidden"));
          });
      add(QStringLiteral("Normalize Rig Weights"),
          [this]() {
            if (controller_ && controller_->normalizeRigWeights()) {
              controller_->setInfoOverlayText(
                  QStringLiteral("Rig Weights"),
                  QStringLiteral("All vertex weights normalized"));
            }
          },
          rigLayer->rig2D().skinMesh() != nullptr);
      add(QStringLiteral("Smooth Rig Weights"),
          [this]() {
            if (controller_ && controller_->smoothRigWeights()) {
              controller_->setInfoOverlayText(
                  QStringLiteral("Rig Weights"),
                  QStringLiteral("Selected bone weights smoothed"));
            }
          },
          rigLayer->rig2D().skinMesh() != nullptr);
      add(QStringLiteral("Mirror Rig Weights"),
          [this]() {
            if (controller_ && controller_->mirrorRigWeights()) {
              controller_->setInfoOverlayText(
                  QStringLiteral("Rig Weights"),
                  QStringLiteral("Selected bone weights mirrored"));
            }
          },
          rigLayer->rig2D().skinMesh() != nullptr);
      add(QStringLiteral("Capture Rig Pose"),
          [this]() {
            if (controller_ && controller_->captureRigPose()) {
              controller_->setInfoOverlayText(
                  QStringLiteral("Rig Pose"),
                  QStringLiteral("Current pose captured to clipboard"));
            }
          },
          rigLayer->rig2D().rootBone() != nullptr ||
              !rigLayer->rig2D().controls().isEmpty());
      add(QStringLiteral("Apply Captured Rig Pose (50%)"),
          [this]() {
            if (controller_ && controller_->applyCapturedRigPose(0.5f)) {
              controller_->setInfoOverlayText(
                  QStringLiteral("Rig Pose"),
                  QStringLiteral("Captured pose blended at 50%"));
            }
          },
          rigLayer->rig2D().rootBone() != nullptr ||
              !rigLayer->rig2D().controls().isEmpty());
      add(QStringLiteral("Save Rig Pose Slot 1"),
          [this]() {
            if (controller_ && controller_->saveRigPoseSlot(1)) {
              controller_->setInfoOverlayText(
                  QStringLiteral("Rig Pose"),
                  QStringLiteral("Pose saved to slot 1"));
            }
          },
          rigLayer->rig2D().rootBone() != nullptr ||
              !rigLayer->rig2D().controls().isEmpty());
      add(QStringLiteral("Apply Rig Pose Slot 1 (50%)"),
          [this]() {
            if (controller_ && controller_->applyRigPoseSlot(1, 0.5f)) {
              controller_->setInfoOverlayText(
                  QStringLiteral("Rig Pose"),
                  QStringLiteral("Slot 1 blended at 50%"));
            }
          },
          rigLayer->rig2D().rootBone() != nullptr ||
              !rigLayer->rig2D().controls().isEmpty());
      add(QStringLiteral("Clear Rig Pose Slots"),
          [this]() {
            if (controller_) {
              controller_->clearRigPoseSlots();
              controller_->setInfoOverlayText(
                  QStringLiteral("Rig Pose"),
                  QStringLiteral("Pose slots and clipboard cleared"));
            }
          });
    }
    add(QStringLiteral("Place Work Cursor Here"),
        [this, viewportPos]() {
          if (controller_) {
            controller_->placeWorkCursorAtViewportPos(
                ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                    viewportPos));
            controller_->setWorkCursorLabel(
                QStringLiteral("Placed in %1").arg(QStringLiteral("Active View")));
            controller_->setInfoOverlayText(
                QStringLiteral("Work Cursor"),
                QStringLiteral("Placed at the active viewport position"));
          }
        });
    add(QStringLiteral("Center Work Cursor"),
        [this, comp]() {
          if (!controller_ || !comp) {
            return;
          }
          const QSize size = comp->settings().compositionSize();
          controller_->setWorkCursorCanvasPosition(
              ArtifactCore::Coordinates::CompositionPoint2{
                  static_cast<float>(size.width() * 0.5),
                  static_cast<float>(size.height() * 0.5)});
          controller_->setWorkCursorLabel(
              QStringLiteral("Centered in %1").arg(QStringLiteral("Active View")));
          controller_->setInfoOverlayText(
              QStringLiteral("Work Cursor"),
              QStringLiteral("Centered in the composition"));
        },
        comp != nullptr);
    add(QStringLiteral("Cursor to Selection"),
        [this]() {
          if (controller_ && controller_->moveWorkCursorToSelection()) {
            controller_->setWorkCursorLabel(QStringLiteral("Selection"));
            controller_->setInfoOverlayText(
                QStringLiteral("3D Cursor"),
                QStringLiteral("Moved to selection center"));
          }
        },
        selectedCount > 0);
    add(QStringLiteral("Cursor to World Origin"),
        [this]() {
          if (controller_) {
            controller_->moveWorkCursorToWorldOrigin();
            controller_->setWorkCursorLabel(QStringLiteral("World Origin"));
            controller_->setInfoOverlayText(
                QStringLiteral("3D Cursor"),
                QStringLiteral("Moved to world origin"));
          }
        });
    add(QStringLiteral("Clear Work Cursor"),
        [this]() {
          if (controller_) {
            controller_->clearWorkCursor();
            controller_->clearInfoOverlayText();
          }
        },
        controller_->isWorkCursorVisible());
    addSeparator();
    const auto describeLayerMenuTitle = [&](const ArtifactAbstractLayerPtr &targetLayer) {
      if (!targetLayer) {
        return QStringLiteral("Layer");
      }
      QString typeText = QStringLiteral("Layer");
      const QString className = targetLayer->className().toQString();
      if (targetLayer->isNullLayer() ||
          className.contains(QStringLiteral("Null"), Qt::CaseInsensitive)) {
        typeText = QStringLiteral("Null Layer");
      } else if (targetLayer->isAdjustmentLayer() ||
                 className.contains(QStringLiteral("Adjust"), Qt::CaseInsensitive)) {
        typeText = QStringLiteral("Adjustment Layer");
      } else if ((comp && targetLayer && comp->isGroupLayerResolved(targetLayer)) ||
                 targetLayer->isGroupLayer() ||
                 className.contains(QStringLiteral("Group"), Qt::CaseInsensitive)) {
        const bool exclusive = comp ? comp->isGroupExclusive(targetLayer->id())
                                    : targetLayer->hasExclusiveChildSelection();
        typeText = exclusive
            ? QStringLiteral("Multiplexer Group")
            : QStringLiteral("Group Layer");
      } else if (targetLayer->isCloneLayer() ||
                 className.contains(QStringLiteral("Clone"), Qt::CaseInsensitive)) {
        typeText = QStringLiteral("Clone Layer");
      } else if (className.contains(QStringLiteral("Text"), Qt::CaseInsensitive)) {
        typeText = QStringLiteral("Text Layer");
      } else if (ArtifactCore::dynamicPointerCast<ArtifactNoiseLayer>(targetLayer)) {
        typeText = QStringLiteral("Noise Layer");
      } else if (className.contains(QStringLiteral("Image"), Qt::CaseInsensitive)) {
        typeText = QStringLiteral("Image Layer");
      } else if (className.contains(QStringLiteral("Paint"), Qt::CaseInsensitive)) {
        typeText = QStringLiteral("Paint Layer");
      } else if (className.contains(QStringLiteral("Svg"), Qt::CaseInsensitive) ||
                 className.contains(QStringLiteral("Shape"), Qt::CaseInsensitive)) {
        typeText = QStringLiteral("SVG Layer");
      } else if (className.contains(QStringLiteral("Audio"), Qt::CaseInsensitive)) {
        typeText = QStringLiteral("Audio Layer");
      } else if (className.contains(QStringLiteral("Video"), Qt::CaseInsensitive)) {
        typeText = QStringLiteral("Video Layer");
      } else if (className.contains(QStringLiteral("Camera"), Qt::CaseInsensitive)) {
        typeText = QStringLiteral("Camera Layer");
      } else if (className.contains(QStringLiteral("Light"), Qt::CaseInsensitive)) {
        typeText = QStringLiteral("Light Layer");
      } else if (className.contains(QStringLiteral("Composition"), Qt::CaseInsensitive)) {
        typeText = QStringLiteral("Precomp Layer");
      } else if (targetLayer->is3D()) {
        typeText = QStringLiteral("3D Model Layer");
      }
      QString statePrefix;
      if (svc && svc->isLayerLockedInCurrentComposition(layerId)) {
        statePrefix = QStringLiteral("Locked");
      } else if (svc && !svc->isLayerVisibleInCurrentComposition(layerId)) {
        statePrefix = QStringLiteral("Hidden");
      } else if (svc && svc->isLayerSoloInCurrentComposition(layerId)) {
        statePrefix = QStringLiteral("Solo");
      } else if (svc && svc->isLayerShyInCurrentComposition(layerId)) {
        statePrefix = QStringLiteral("Shy");
      }
      const QString nameText = targetLayer->layerName().trimmed().isEmpty()
                                   ? QStringLiteral("Layer")
                                   : targetLayer->layerName().trimmed();
      if (statePrefix.isEmpty()) {
        return QStringLiteral("%1 • %2").arg(typeText, nameText);
      }
      return QStringLiteral("%1 %2 • %3").arg(statePrefix, typeText, nameText);
    };
    const auto describeContextSubtitle = [&](bool layerContext) {
      QStringList parts;
      parts.push_back(layerContext ? QStringLiteral("Layer actions")
                                   : QStringLiteral("Viewport actions"));
      if (layerContext && selectedCount > 1) {
        parts.push_back(QStringLiteral("%1 selected").arg(selectedCount));
      }
      if (!layerContext && clipboardHasLayerData) {
        parts.push_back(QStringLiteral("Clipboard ready"));
      }
      return parts.join(QStringLiteral(" • "));
    };
    const auto selectedLayersInComposition = [&]() {
      QVector<ArtifactAbstractLayerPtr> selected;
      if (!selection || !comp) {
        return selected;
      }
      const auto selectedSet = selection->selectedLayers();
      if (selectedSet.isEmpty()) {
        return selected;
      }
      const auto &orderedLayers = comp->allLayerRef();
      for (const auto &orderedLayer : orderedLayers) {
        if (orderedLayer && selectedSet.contains(orderedLayer)) {
          selected.push_back(orderedLayer);
        }
      }
      return selected;
    };
    const auto pasteLayersHere = [this]() {
      auto *service = ArtifactProjectService::instance();
      if (!service) {
        return;
      }
      const auto compNow = currentComposition();
      if (!compNow) {
        return;
      }
      const QJsonArray layersArray =
          ArtifactCore::ClipboardManager::instance().pasteLayers();
      if (layersArray.isEmpty()) {
        return;
      }
      auto *selectionManager = ArtifactLayerSelectionManager::instance();
      ArtifactAbstractLayerPtr anchorLayer;
      int anchorIndex = -1;
      if (selectionManager) {
        anchorLayer = selectionManager->currentLayer();
        if (anchorLayer) {
          const auto &layers = compNow->allLayerRef();
          for (int i = 0; i < layers.size(); ++i) {
            if (layers[i] && layers[i]->id() == anchorLayer->id()) {
              anchorIndex = i;
              break;
            }
          }
        }
      }
      if (selectionManager) {
        selectionManager->clearSelection();
      }
      int pasted = 0;
      QVector<ArtifactAbstractLayerPtr> pastedLayers;
      QHash<QString, LayerID> pastedLayerIdMap;
      for (const auto &val : layersArray) {
        if (!val.isObject()) {
          continue;
        }
        const QJsonObject sourceLayerObject = val.toObject();
        const QString sourceLayerId =
            sourceLayerObject.value(QStringLiteral("id")).toString().trimmed();
        QJsonObject layerObject = sourceLayerObject;
        layerObject.remove(QStringLiteral("id"));
        auto pastedLayer = ArtifactLayerFactory::createFromJson(layerObject);
        if (!pastedLayer) {
          continue;
        }
        pastedLayer->setLayerName(pastedLayer->layerName() +
                                  QStringLiteral(" (Copy)"));
        auto result = compNow->appendLayerTop(pastedLayer);
        if (!result.success) {
          continue;
        }
        if (anchorIndex >= 0) {
          const auto &layers = compNow->allLayerRef();
          int pastedIndex = -1;
          for (int i = 0; i < layers.size(); ++i) {
            if (layers[i] && layers[i]->id() == pastedLayer->id()) {
              pastedIndex = i;
              break;
            }
          }
          const int targetIndex = std::clamp(
              anchorIndex + pasted, 0,
              std::max(0, static_cast<int>(layers.size()) - 1));
          if (pastedIndex >= 0 && pastedIndex != targetIndex) {
            compNow->moveLayerToIndex(pastedLayer->id(), targetIndex);
          }
        }
        if (selectionManager) {
          selectionManager->addToSelection(pastedLayer);
        }
        pastedLayers.push_back(pastedLayer);
        if (!sourceLayerId.isEmpty() && !LayerID(sourceLayerId).isNil()) {
          pastedLayerIdMap.insert(sourceLayerId, pastedLayer->id());
        }
        ++pasted;
      }
      if (pasted == 0) {
        QMessageBox::warning(this, QStringLiteral("Paste Layers"),
                             QStringLiteral("No layers could be pasted."));
        return;
      }

      for (const auto &pastedLayer : pastedLayers) {
        if (!pastedLayer) {
          continue;
        }
        const auto parentId = pastedLayer->parentLayerId();
        const auto parentIt = pastedLayerIdMap.constFind(parentId.toString());
        if (parentIt != pastedLayerIdMap.constEnd()) {
          pastedLayer->setParentById(parentIt.value());
        }
        if (auto *cloneLayer = dynamic_cast<ArtifactCloneLayer *>(
                pastedLayer.get())) {
          auto cloneSettings = cloneLayer->cloneSettings();
          const auto sourceIt = pastedLayerIdMap.constFind(
              cloneSettings.sourceLayerId.toString());
          if (sourceIt != pastedLayerIdMap.constEnd()) {
            cloneSettings.sourceLayerId = sourceIt.value();
            cloneLayer->setCloneSettings(cloneSettings);
          }
        }
        auto matteReferences = pastedLayer->matteReferences();
        bool matteReferencesChanged = false;
        for (auto &matteReference : matteReferences) {
          const auto sourceIt = pastedLayerIdMap.constFind(
              matteReference.sourceLayerId.toString());
          if (sourceIt != pastedLayerIdMap.constEnd()) {
            matteReference.sourceLayerId = sourceIt.value();
            matteReferencesChanged = true;
          }
        }
        if (matteReferencesChanged) {
          pastedLayer->setMatteReferences(matteReferences);
        }
      }

      // Repackage the already-created layers as one undoable operation. The
      // layers are temporarily removed so the existing Add/Move commands can
      // replay the exact insertion order without introducing a new command type.
      auto transaction = std::make_unique<MacroUndoCommand>(
          QStringLiteral("Paste Layers"));
      struct PastedUndoEntry {
        ArtifactAbstractLayerPtr layer;
        int index = -1;
        std::unique_ptr<AddLayerCommand> addCommand;
      };
      std::vector<PastedUndoEntry> undoEntries;
      for (const auto &pastedLayer : pastedLayers) {
        if (!pastedLayer) continue;
        const auto currentLayers = compNow->allLayerRef();
        const int currentIndex = currentLayers.indexOf(pastedLayer);
        if (currentIndex < 0) continue;
        undoEntries.push_back(PastedUndoEntry{
            pastedLayer, currentIndex,
            std::make_unique<AddLayerCommand>(compNow, pastedLayer)});
      }
      for (auto &entry : undoEntries) {
        if (!entry.layer) continue;
        compNow->removeLayer(entry.layer->id());
        transaction->addChild(std::move(entry.addCommand));
        transaction->addChild(std::make_unique<MoveLayerIndexCommand>(
            compNow, entry.layer, 0, entry.index));
      }
      bool pushed = false;
      if (auto* manager = UndoManager::instance()) {
        pushed = manager->push(std::move(transaction));
      }
      if (!pushed) {
        for (const auto &entry : undoEntries) {
          if (!entry.layer || compNow->containsLayerById(entry.layer->id())) {
            continue;
          }
          compNow->appendLayerTop(entry.layer);
        }
        for (const auto &entry : undoEntries) {
          if (!entry.layer || entry.index < 0 ||
              !compNow->containsLayerById(entry.layer->id())) {
            continue;
          }
          compNow->moveLayerToIndex(entry.layer->id(), entry.index);
        }
        compNow->changed();
      }
    };
    const auto copyLayerBundle = [this, svc, comp, layer, selectedLayersInComposition]() {
      QVector<ArtifactAbstractLayerPtr> layersToCopy = selectedLayersInComposition();
      if (layersToCopy.isEmpty() && layer) {
        layersToCopy.push_back(layer);
      }
      if (layersToCopy.isEmpty()) {
        return;
      }

      QJsonArray layerJsonArray;
      for (const auto &copyLayer : layersToCopy) {
        if (copyLayer) {
          layerJsonArray.append(copyLayer->toJson());
        }
      }
      if (layerJsonArray.isEmpty()) {
        return;
      }

      QJsonObject metadata;
      metadata[QStringLiteral("sourceProjectName")] = svc ? svc->projectName().toQString() : QString();
      metadata[QStringLiteral("sourceCompositionName")] =
          comp ? comp->settings().compositionName().toQString() : QString();
      if (layersToCopy.size() == 1 && layersToCopy.first()) {
        metadata[QStringLiteral("sourceLayerId")] = layersToCopy.first()->id().toString();
        metadata[QStringLiteral("sourceLayerName")] = layersToCopy.first()->layerName();
      } else {
        QJsonArray sourceLayerIds;
        QJsonArray sourceLayerNames;
        for (const auto &copyLayer : layersToCopy) {
          if (!copyLayer) {
            continue;
          }
          sourceLayerIds.append(copyLayer->id().toString());
          sourceLayerNames.append(copyLayer->layerName());
        }
        metadata[QStringLiteral("sourceLayerIds")] = sourceLayerIds;
        metadata[QStringLiteral("sourceLayerNames")] = sourceLayerNames;
      }

      const QString bundleTitle = layersToCopy.size() == 1 && layersToCopy.first()
                                      ? layersToCopy.first()->layerName()
                                      : QStringLiteral("%1 layer(s)").arg(layerJsonArray.size());
      ArtifactCore::ClipboardManager::instance().copyLayerBundle(layerJsonArray, bundleTitle, metadata);
    };
    if (layer) {
      title = describeLayerMenuTitle(layer);
      subtitle = describeContextSubtitle(true);
      const bool selected = controller_->selectedLayerId() == layerId;
      if (!selected) {
        add(QStringLiteral("Select Layer"), [this, layerId]() {
          if (controller_) controller_->setSelectedLayerId(layerId);
        });
      }
      add(QStringLiteral("Focus Layer"), [this, layerId]() {
        if (controller_) {
          controller_->setSelectedLayerId(layerId);
          controller_->focusSelectedLayer();
        }
      });
      if (ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer)) {
        add(QStringLiteral("Edit Text"), [this, layer]() {
          editTextLayerInline(this, layer, controller_);
        });
      }
      add(QStringLiteral("Copy Layer"), [layer]() {
        ArtifactCore::ClipboardManager::instance().copyLayer(layer->toJson(),
                                                             layer->layerName());
      });
      add(QStringLiteral("Add Animation Layer"), [layer]() {
        if (!layer) return;
        const QJsonObject before = layer->animationLayersSnapshot();
        const std::size_t layerIndex = layer->animationLayers().addLayer();
        layer->animationLayers().layer(layerIndex).values.setCurrent(layer->opacity());
        const QJsonObject after = layer->animationLayersSnapshot();
        layer->restoreAnimationLayersSnapshot(before);
        commitAnimationLayerSnapshot(layer, before, after);
      });
      add(QStringLiteral("Add Transform Animation Layers"), [layer]() {
        if (!layer) return;
        const QJsonObject before = layer->animationLayersSnapshot();
        static const QStringList paths{
            QStringLiteral("transform.position.x"),
            QStringLiteral("transform.position.y"),
            QStringLiteral("transform.rotation"),
            QStringLiteral("transform.scale.x"),
            QStringLiteral("transform.scale.y"),
            QStringLiteral("transform.anchor.x"),
            QStringLiteral("transform.anchor.y")};
        for (const auto &path : paths) {
          auto &stack = layer->animationLayerStack(path);
          const std::size_t layerIndex = stack.addLayer();
          stack.layer(layerIndex).values.setCurrent(
              path.contains(QStringLiteral("scale")) ? 1.0f : 0.0f);
        }
        const QJsonObject after = layer->animationLayersSnapshot();
        layer->restoreAnimationLayersSnapshot(before);
        commitAnimationLayerSnapshot(layer, before, after);
      });
      add(QStringLiteral("Remove Transform Animation Layers"), [layer]() {
        if (!layer) return;
        const QJsonObject before = layer->animationLayersSnapshot();
        static const QStringList paths{
            QStringLiteral("transform.position.x"),
            QStringLiteral("transform.position.y"),
            QStringLiteral("transform.rotation"),
            QStringLiteral("transform.scale.x"),
            QStringLiteral("transform.scale.y"),
            QStringLiteral("transform.anchor.x"),
            QStringLiteral("transform.anchor.y")};
        for (const auto &path : paths) {
          auto &stack = layer->animationLayerStack(path);
          stack.clear();
        }
        const QJsonObject after = layer->animationLayersSnapshot();
        layer->restoreAnimationLayersSnapshot(before);
        commitAnimationLayerSnapshot(layer, before, after);
      });
      add(QStringLiteral("Bake Animation Layers at Current Frame"), [layer]() {
        if (!layer) return;
        const QJsonObject before = layer->animationLayersSnapshot();
        layer->bakeAnimationLayersAtCurrentFrame();
        const QJsonObject after = layer->animationLayersSnapshot();
        layer->restoreAnimationLayersSnapshot(before);
        commitAnimationLayerSnapshot(layer, before, after);
      });
      add(QStringLiteral("Bake Animation Layers Over Work Area"), [layer, comp]() {
        if (!layer || !comp) return;
        const auto range = comp->workAreaRange();
        if (!range.isValid() || range.isEmpty()) return;
        const QJsonObject before = layer->animationLayersSnapshot();
        layer->bakeAnimationLayersOverRange(range.start(), range.end());
        const QJsonObject after = layer->animationLayersSnapshot();
        layer->restoreAnimationLayersSnapshot(before);
        commitAnimationLayerSnapshot(layer, before, after);
      });
      if (layer->animationLayers().layerCount() > 0) {
        add(QStringLiteral("Remove Top Animation Layer"), [layer]() {
          if (!layer || layer->animationLayers().layerCount() == 0) return;
          const QJsonObject before = layer->animationLayersSnapshot();
          layer->animationLayers().removeLayer(
              layer->animationLayers().layerCount() - 1);
          const QJsonObject after = layer->animationLayersSnapshot();
          layer->restoreAnimationLayersSnapshot(before);
          commitAnimationLayerSnapshot(layer, before, after);
        });
      }
      add(selectedCount > 1 ? QStringLiteral("Copy Selected Layers as Bundle")
                            : QStringLiteral("Copy Layer as Bundle"),
          copyLayerBundle);
      add(selectedCount > 1 ? QStringLiteral("Send Selected Layers to Main Project")
                            : QStringLiteral("Send Layer to Main Project"),
          [this, layer, svc, comp, selectedLayersInComposition]() {
            QVector<ArtifactAbstractLayerPtr> layersToSend = selectedLayersInComposition();
            if (layersToSend.isEmpty() && layer) {
              layersToSend.push_back(layer);
            }
            if (layersToSend.isEmpty()) {
              return;
            }

            QJsonArray layerJsonArray;
            for (const auto &sendLayer : layersToSend) {
              if (sendLayer) {
                layerJsonArray.append(sendLayer->toJson());
              }
            }
            if (layerJsonArray.isEmpty()) {
              return;
            }

            QJsonObject bundle;
            bundle[QStringLiteral("bundleKind")] = QStringLiteral("layer");
            bundle[QStringLiteral("bundleTitle")] =
                layersToSend.size() == 1 && layersToSend.first()
                    ? layersToSend.first()->layerName()
                    : QStringLiteral("%1 layer(s)").arg(layerJsonArray.size());
            bundle[QStringLiteral("layers")] = layerJsonArray;
            bundle[QStringLiteral("sourceProjectName")] =
                svc ? svc->projectName().toQString() : QString();
            bundle[QStringLiteral("sourceCompositionName")] =
                comp ? comp->settings().compositionName().toQString() : QString();
            if (layersToSend.size() == 1 && layersToSend.first()) {
              bundle[QStringLiteral("sourceLayerId")] =
                  layersToSend.first()->id().toString();
              bundle[QStringLiteral("sourceLayerName")] =
                  layersToSend.first()->layerName();
            }
            QString error;
            if (!sendProjectBundleToMainProject(bundle, &error)) {
              QMessageBox::warning(this, QStringLiteral("Send Bundle"),
                  error.isEmpty() ? QStringLiteral("Failed to send layer bundle to the main project.")
                                  : error);
            }
          });
      add(QStringLiteral("Paste Layers Here"), pasteLayersHere,
          clipboardHasLayerData);
      addSeparator();
      const bool visible =
          svc ? svc->isLayerVisibleInCurrentComposition(layerId) : true;
      add(visible ? QStringLiteral("Hide Layer")
                  : QStringLiteral("Show Layer"),
          [layerId, visible]() {
            auto *svc = ArtifactProjectService::instance();
            if (!svc) return;
            auto comp = svc->currentComposition().lock();
            if (!comp) return;
            auto l = comp->layerById(layerId);
            if (!l) return;
            auto command = std::make_unique<SetLayerVisibilityCommand>(l, !visible);
            bool applied = false;
            if (auto* manager = UndoManager::instance()) {
              applied = manager->push(std::move(command));
            } else {
              command->redo();
              applied = command->lastOperationSucceeded();
            }
            if (!applied) return;
          });
      const bool locked =
          svc ? svc->isLayerLockedInCurrentComposition(layerId) : false;
      add(locked ? QStringLiteral("Unlock Layer")
                 : QStringLiteral("Lock Layer"),
          [layerId, locked]() {
            auto *svc = ArtifactProjectService::instance();
            if (!svc) return;
            auto comp = svc->currentComposition().lock();
            if (!comp) return;
            auto l = comp->layerById(layerId);
            if (!l) return;
            auto command = std::make_unique<SetLayerLockCommand>(l, !locked);
            bool applied = false;
            if (auto* manager = UndoManager::instance()) {
              applied = manager->push(std::move(command));
            } else {
              command->redo();
              applied = command->lastOperationSucceeded();
            }
            if (!applied) return;
          });
      const bool solo =
          svc ? svc->isLayerSoloInCurrentComposition(layerId) : false;
      add(solo ? QStringLiteral("Unsolo Layer")
               : QStringLiteral("Solo Layer"),
          [layerId, solo]() {
            auto *svc = ArtifactProjectService::instance();
            if (!svc) return;
            auto comp = svc->currentComposition().lock();
            if (!comp) return;
            auto l = comp->layerById(layerId);
            if (!l) return;
            auto command = std::make_unique<SetLayerSoloCommand>(l, !solo);
            bool applied = false;
            if (auto* manager = UndoManager::instance()) {
              applied = manager->push(std::move(command));
            } else {
              command->redo();
              applied = command->lastOperationSucceeded();
            }
            if (!applied) return;
          });
      const bool shy = svc ? svc->isLayerShyInCurrentComposition(layerId) : false;
      add(shy ? QStringLiteral("Unshy Layer")
              : QStringLiteral("Shy Layer"),
          [layerId, shy]() {
            auto *svc = ArtifactProjectService::instance();
            if (!svc) return;
            auto comp = svc->currentComposition().lock();
            if (!comp) return;
            auto l = comp->layerById(layerId);
            if (!l) return;
            auto command = std::make_unique<SetLayerShyCommand>(l, !shy);
            bool applied = false;
            if (auto* manager = UndoManager::instance()) {
              applied = manager->push(std::move(command));
            } else {
              command->redo();
              applied = command->lastOperationSucceeded();
            }
            if (!applied) return;
          });
      add(QStringLiteral("Center Layer"), [this, layerId]() {
        auto *service = ArtifactProjectService::instance();
        const auto compNow = currentComposition();
        const auto clickedLayer =
            compNow ? compNow->layerById(layerId) : ArtifactAbstractLayerPtr{};
        if (!service || !compNow || !clickedLayer) {
          return;
        }
        const QSize compSize = compNow->settings().compositionSize();
        const float compCenterX =
            static_cast<float>(compSize.width() > 0 ? compSize.width() : 1920) *
            0.5f;
        const float compCenterY =
            static_cast<float>(compSize.height() > 0 ? compSize.height() : 1080) *
            0.5f;
        const auto current = clickedLayer->position3D();
        const float deltaX = compCenterX - current.x;
        const float deltaY = compCenterY - current.y;
        if (std::abs(deltaX) <= 0.0001f && std::abs(deltaY) <= 0.0001f) {
          return;
        }
        const auto playback = ArtifactPlaybackService::instance();
        const auto currentFrame = playback
            ? playback->currentFrame()
            : compNow->framePosition();
        auto command = std::make_unique<MoveLayerCommand>(
            clickedLayer, deltaX, deltaY, currentFrame.framePosition());
        if (auto* manager = UndoManager::instance()) {
          if (!manager->push(std::move(command))) return;
        } else {
          command->redo();
          if (!command->lastOperationSucceeded()) return;
        }
      });
      if (selected && layer->is3D()) {
        add(QStringLiteral("Reset 3D Transform"), [this]() {
          if (controller_) {
            controller_->resetSelected3DTransform();
          }
        });
        add(QStringLiteral("Edit 3D Transform Numerically…"), [this, layer]() {
          if (!controller_ || !layer || !layer->is3D()) return;
          const auto currentPosition = layer->position3D();
          const auto currentRotation = layer->rotation3D();
          const QVector3D currentScale(layer->transform3D().scaleX(),
                                        layer->transform3D().scaleY(), 1.0f);
          bool accepted = false;
          const auto read = [this, &accepted](const QString& label,
                                               double value,
                                               double minimum,
                                               double maximum) {
            return QInputDialog::getDouble(this, QStringLiteral("3D Transform"),
                                           label, value, minimum, maximum, 3,
                                           &accepted);
          };
          const double px = read(QStringLiteral("Position X"), currentPosition.x,
                                 -1000000.0, 1000000.0);
          if (!accepted) return;
          const double py = read(QStringLiteral("Position Y"), currentPosition.y,
                                 -1000000.0, 1000000.0);
          if (!accepted) return;
          const double pz = read(QStringLiteral("Position Z"), currentPosition.z,
                                 -1000000.0, 1000000.0);
          if (!accepted) return;
          const double rx = read(QStringLiteral("Rotation X"), currentRotation.x(),
                                 -36000.0, 36000.0);
          if (!accepted) return;
          const double ry = read(QStringLiteral("Rotation Y"), currentRotation.y(),
                                 -36000.0, 36000.0);
          if (!accepted) return;
          const double rz = read(QStringLiteral("Rotation Z"), currentRotation.z(),
                                 -36000.0, 36000.0);
          if (!accepted) return;
          const double sx = read(QStringLiteral("Scale X"), currentScale.x(),
                                 0.001, 10000.0);
          if (!accepted) return;
          const double sy = read(QStringLiteral("Scale Y"), currentScale.y(),
                                 0.001, 10000.0);
          if (!accepted) return;
          const QVector3D position(static_cast<float>(px), static_cast<float>(py),
                                   static_cast<float>(pz));
          const QVector3D rotation(static_cast<float>(rx), static_cast<float>(ry),
                                   static_cast<float>(rz));
          const QVector3D scale(static_cast<float>(sx), static_cast<float>(sy), 1.0f);
          controller_->setSelected3DTransform(
              ArtifactCore::Coordinates::layerLocalPoint3FromQVector3D(position),
              ArtifactCore::Units::eulerDegreesFromQVector3D(rotation),
              ArtifactCore::Units::scale3FromQVector3D(scale));
        });
        add(QStringLiteral("Copy 3D Transform"), [layer]() {
          if (!layer || !layer->is3D()) return;
          const auto position = layer->position3D();
          const auto rotation = layer->rotation3D();
          const auto scale = QVector3D(layer->transform3D().scaleX(),
                                       layer->transform3D().scaleY(), 1.0f);
          ArtifactCore::LayeredConfigStore::instance().setValue(
              QStringLiteral("Viewport/3DTransformClipboard"),
              QVariantList{
                  position.x, position.y, position.z, rotation.x(),
                  rotation.y(), rotation.z(), scale.x(), scale.y(), scale.z()});
        });
        const QVariantList transformClipboard =
            ArtifactCore::LayeredConfigStore::instance()
                .value(QStringLiteral("Viewport/3DTransformClipboard"))
                .toList();
        add(QStringLiteral("Paste 3D Transform"), [this, transformClipboard]() {
          if (!controller_ || transformClipboard.size() < 8) return;
          const auto finite = [](float value) {
            return std::isfinite(static_cast<double>(value));
          };
          const QVector3D position(transformClipboard.at(0).toFloat(),
                                   transformClipboard.at(1).toFloat(),
                                   transformClipboard.at(2).toFloat());
          const QVector3D rotation(transformClipboard.at(3).toFloat(),
                                   transformClipboard.at(4).toFloat(),
                                   transformClipboard.at(5).toFloat());
          const QVector3D scale(transformClipboard.at(6).toFloat(),
                                transformClipboard.at(7).toFloat(),
                                transformClipboard.size() > 8
                                    ? transformClipboard.at(8).toFloat()
                                    : 1.0f);
          if (!finite(position.x()) || !finite(position.y()) ||
              !finite(position.z()) || !finite(rotation.x()) ||
              !finite(rotation.y()) || !finite(rotation.z()) ||
              !finite(scale.x()) || !finite(scale.y()) || !finite(scale.z())) {
            return;
          }
          controller_->setSelected3DTransform(
              ArtifactCore::Coordinates::layerLocalPoint3FromQVector3D(position),
              ArtifactCore::Units::eulerDegreesFromQVector3D(rotation),
              ArtifactCore::Units::scale3FromQVector3D(scale));
        }, transformClipboard.size() >= 8);
        add(QStringLiteral("Clear 3D Transform Clipboard"), []() {
          auto& config = ArtifactCore::LayeredConfigStore::instance();
          config.removeValue(ArtifactCore::ConfigLayer::Project,
                             std::string_view("Viewport/3DTransformClipboard"));
          config.removeValue(ArtifactCore::ConfigLayer::User,
                             std::string_view("Viewport/3DTransformClipboard"));
        }, transformClipboard.size() >= 8);
      }
      if (controller_->isShowMotionPathOverlay() && selected) {
        const auto playback = ArtifactPlaybackService::instance();
        const auto currentFrame =
            playback ? playback->currentFrame()
                     : (comp ? comp->framePosition() : FramePosition(0));
        const auto timeScale = std::max<int64_t>(
            1, static_cast<int64_t>(std::llround(safeCompositionFrameRate(comp))));
        const RationalTime time(currentFrame.framePosition(), timeScale);
        const bool hasMotionPathKey =
            layer->transform3D().hasPositionKeyFrameAt(time);
        const auto currentMotionPathInterpolation =
            layer->transform3D().positionXKeyFrameInterpolationAt(time);
        addSeparator();
        add(QStringLiteral("Set Motion Path Keyframe Here"),
            [this]() {
              if (controller_) {
                controller_->setSelectedLayerMotionPathKeyframeAtCurrentFrame();
              }
            },
            !hasMotionPathKey);
        add(QStringLiteral("Remove Motion Path Keyframe Here"),
            [this]() {
              if (controller_) {
                controller_->removeSelectedLayerMotionPathKeyframeAtCurrentFrame();
              }
            },
            hasMotionPathKey);
        addSeparator();
        add(QStringLiteral("Motion Path: Hold"), [this]() {
              if (controller_) {
                controller_->setSelectedLayerMotionPathInterpolationAtCurrentFrame(
                    static_cast<int>(ArtifactCore::InterpolationType::Constant));
              }
            },
            hasMotionPathKey &&
                currentMotionPathInterpolation != ArtifactCore::InterpolationType::Constant);
        add(QStringLiteral("Motion Path: Linear"), [this]() {
              if (controller_) {
                controller_->setSelectedLayerMotionPathInterpolationAtCurrentFrame(
                    static_cast<int>(ArtifactCore::InterpolationType::Linear));
              }
            },
            hasMotionPathKey &&
                currentMotionPathInterpolation != ArtifactCore::InterpolationType::Linear);
        add(QStringLiteral("Motion Path: Ease In"), [this]() {
              if (controller_) {
                controller_->setSelectedLayerMotionPathInterpolationAtCurrentFrame(
                    static_cast<int>(ArtifactCore::InterpolationType::EaseIn));
              }
            },
            hasMotionPathKey &&
                currentMotionPathInterpolation != ArtifactCore::InterpolationType::EaseIn);
        add(QStringLiteral("Motion Path: Ease Out"), [this]() {
              if (controller_) {
                controller_->setSelectedLayerMotionPathInterpolationAtCurrentFrame(
                    static_cast<int>(ArtifactCore::InterpolationType::EaseOut));
              }
            },
            hasMotionPathKey &&
                currentMotionPathInterpolation != ArtifactCore::InterpolationType::EaseOut);
        add(QStringLiteral("Motion Path: Ease In-Out"), [this]() {
              if (controller_) {
                controller_->setSelectedLayerMotionPathInterpolationAtCurrentFrame(
                    static_cast<int>(ArtifactCore::InterpolationType::EaseInOut));
              }
            },
            hasMotionPathKey &&
                currentMotionPathInterpolation != ArtifactCore::InterpolationType::EaseInOut);
        add(QStringLiteral("Motion Path: Bezier"), [this]() {
              if (controller_) {
                controller_->setSelectedLayerMotionPathInterpolationAtCurrentFrame(
                    static_cast<int>(ArtifactCore::InterpolationType::Bezier));
              }
            },
            hasMotionPathKey &&
                currentMotionPathInterpolation != ArtifactCore::InterpolationType::Bezier);
        add(QStringLiteral("Motion Path: Back"), [this]() {
              if (controller_) {
                controller_->setSelectedLayerMotionPathInterpolationAtCurrentFrame(
                    static_cast<int>(ArtifactCore::InterpolationType::BackOut));
              }
            },
            hasMotionPathKey &&
                currentMotionPathInterpolation != ArtifactCore::InterpolationType::BackOut);
        add(QStringLiteral("Motion Path: Expo"), [this]() {
              if (controller_) {
                controller_->setSelectedLayerMotionPathInterpolationAtCurrentFrame(
                    static_cast<int>(ArtifactCore::InterpolationType::Exponential));
              }
            },
            hasMotionPathKey &&
                currentMotionPathInterpolation != ArtifactCore::InterpolationType::Exponential);
      }
      addSeparator();
      const auto parentId =
          svc ? svc->layerParentIdInCurrentComposition(layerId) : LayerID{};
      if (!parentId.isNil()) {
        add(QStringLiteral("Select Parent Layer"), [this, parentId]() {
          auto *service = ArtifactProjectService::instance();
          if (!service) {
            return;
          }
          service->selectLayer(parentId);
        });
        add(QStringLiteral("Unparent Layer"), [layerId]() {
          auto *service = ArtifactProjectService::instance();
          if (!service) {
            return;
          }
          service->clearLayerParentInCurrentComposition(layerId);
        });
      }
      if (comp) {
        const auto &layers = comp->allLayerRef();
        int currentIndex = -1;
        for (int i = 0; i < layers.size(); ++i) {
          if (layers[i] && layers[i]->id() == layerId) {
            currentIndex = i;
            break;
          }
        }
        if (currentIndex >= 0) {
          const int lastIndex = layers.isEmpty() ? 0 : layers.size() - 1;
          if (currentIndex > 0) {
            add(QStringLiteral("Bring Forward"), [layerId, currentIndex]() {
              auto *service = ArtifactProjectService::instance();
              if (!service) {
                return;
              }
              service->moveLayerInCurrentComposition(layerId, currentIndex - 1);
            });
            add(QStringLiteral("Bring to Front"), [this, layerId]() {
              auto *service = ArtifactProjectService::instance();
              const auto compNow = currentComposition();
              if (!service || !compNow) {
                return;
              }
              const auto &layers = compNow->allLayerRef();
              service->moveLayerInCurrentComposition(
                  layerId, std::max(0, static_cast<int>(layers.size()) - 1));
            });
          }
          if (currentIndex < lastIndex) {
            add(QStringLiteral("Send Backward"), [layerId, currentIndex]() {
              auto *service = ArtifactProjectService::instance();
              if (!service) {
                return;
              }
              service->moveLayerInCurrentComposition(layerId, currentIndex + 1);
            });
            add(QStringLiteral("Send to Back"), [layerId]() {
              auto *service = ArtifactProjectService::instance();
              if (!service) {
                return;
              }
              service->moveLayerInCurrentComposition(layerId, 0);
            });
          }
        }
      }
      add(QStringLiteral("Group Selected Layers"), [this]() {
          auto *service = ArtifactProjectService::instance();
          if (!service) return;
          if (!service->groupSelectedLayersWithUndo()) {
            QMessageBox::warning(this, QStringLiteral("Group Layers"),
                                 QStringLiteral("Could not group selected layers."));
          }
        }, selectedCount > 1);
      addSeparator();
      add(QStringLiteral("Ungroup Selected Group"), [this]() {
          auto *service = ArtifactProjectService::instance();
          if (!service) return;
          if (!service->ungroupSelectedGroupWithUndo()) {
            QMessageBox::warning(this, QStringLiteral("Ungroup Layers"),
                                 QStringLiteral("Could not ungroup the selected group."));
          }
        }, (comp && layer) ? comp->isGroupLayerResolved(layer) : layer->isGroupLayer());
      addSeparator();
      add(QStringLiteral("Duplicate Layer"), [this, layerId]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        if (!service->duplicateLayerInCurrentComposition(layerId)) {
          QMessageBox::warning(this, QStringLiteral("Duplicate Layer"),
                               QStringLiteral("Layer duplication failed."));
        }
      });
      add(QStringLiteral("Rename Layer"), [this, layerId]() {
        auto *service = ArtifactProjectService::instance();
        const auto compNow = currentComposition();
        if (!service || !compNow) {
          return;
        }
        const QString currentName = service->layerNameInCurrentComposition(layerId);
        bool ok = false;
        const QString newName = QInputDialog::getText(
            this, QStringLiteral("Rename Layer"), QStringLiteral("Layer name:"),
            QLineEdit::Normal, currentName, &ok);
        if (!ok) {
          return;
        }
        const QString trimmed = newName.trimmed();
        if (trimmed.isEmpty()) {
          return;
        }
        if (!service->renameLayerInCurrentComposition(layerId, trimmed)) {
          QMessageBox::warning(this, QStringLiteral("Rename Layer"),
                               QStringLiteral("Layer rename failed."));
        }
      });
      add(QStringLiteral("Delete Layer"), [this, layerId]() {
        auto *service = ArtifactProjectService::instance();
        const auto compNow = currentComposition();
        if (!service || !compNow) {
          return;
        }
        const QString message =
            service->layerRemovalConfirmationMessage(compNow->id(), layerId);
        const auto response = QMessageBox::question(
            this, QStringLiteral("Delete Layer"), message,
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (response != QMessageBox::Yes) {
          return;
        }
        if (!service->removeLayerFromComposition(compNow->id(), layerId)) {
          QMessageBox::warning(this, QStringLiteral("Delete Layer"),
                               QStringLiteral("Layer deletion failed."));
        }
      });
    } else {
      title = QStringLiteral("View");
      subtitle = describeContextSubtitle(false);
      add(QStringLiteral("New Text Layer"), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        ArtifactTextLayerInitParams params(QStringLiteral("Text 1"));
        service->addLayerToCurrentComposition(params);
      });
      add(QStringLiteral("Import SRT/WebVTT as Text Keyframes..."), [this]() {
        auto *service = ArtifactProjectService::instance();
        const auto compNow = currentComposition();
        if (!service || !compNow) {
          return;
        }
        const QString path = QFileDialog::getOpenFileName(
            this, QStringLiteral("Import Subtitles as Text Keyframes"), QString(),
            QStringLiteral("Subtitles (*.srt *.vtt *.ass);;SubRip (*.srt);;WebVTT (*.vtt);;ASS/SSA (*.ass);;All Files (*.*)"));
        if (path.isEmpty()) {
          return;
        }
        QVector<QString> warnings;
        if (!QFile::exists(path)) {
          QMessageBox::warning(this, QStringLiteral("Subtitle Import"),
                               QStringLiteral("Subtitle file does not exist."));
          return;
        }
        QFile subtitleFile(path);
        if (!subtitleFile.open(QIODevice::ReadOnly)) {
          QMessageBox::warning(this, QStringLiteral("Subtitle Import"),
                               QStringLiteral("Could not open subtitle file."));
          return;
        }
        const auto subtitleText = QString::fromUtf8(subtitleFile.readAll());
        const auto timeBase = ArtifactCore::NLE::TimeBase{
            1, static_cast<int32_t>(compositionFrameRateScale(compNow)), false};
        const QString subtitleSuffix = QFileInfo(path).suffix().toLower();
        const auto cues = subtitleSuffix == QStringLiteral("vtt")
                              ? ArtifactCore::NLE::OtioAdapter::importWebVtt(
                                    subtitleText, timeBase, &warnings)
                              : subtitleSuffix == QStringLiteral("ass")
                                  ? ArtifactCore::NLE::OtioAdapter::importAss(
                                        subtitleText, timeBase, &warnings)
                                  : ArtifactCore::NLE::OtioAdapter::importSrt(
                                        subtitleText, timeBase, &warnings);
        if (cues.isEmpty()) {
          QMessageBox::warning(this, QStringLiteral("Subtitle Import"),
                               warnings.isEmpty()
                                   ? QStringLiteral("No subtitle cues were found.")
                                   : warnings.join(QStringLiteral("\n")));
          return;
        }
        ArtifactTextLayerInitParams params(QStringLiteral("Imported Subtitles"));
        service->addLayerToCurrentComposition(params, true);
        const auto importedComp = currentComposition();
        if (!importedComp || importedComp->allLayerRef().empty()) {
          return;
        }
        const auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(
            importedComp->allLayerRef().back());
        if (!textLayer) {
          return;
        }
        const auto textProperty = textLayer->getProperty(QStringLiteral("text.value"));
        if (!textProperty) {
          return;
        }
        textProperty->clearKeyFrames();
        const double fps = safeCompositionFrameRate(compNow);
        for (const auto &cue : cues) {
          textProperty->addKeyFrame(
              ArtifactCore::RationalTime(cue.range.start(), fps),
              QVariant(cue.text), ArtifactCore::InterpolationType::Constant);
        }
        const auto &lastCue = cues.constLast();
        textProperty->addKeyFrame(
            ArtifactCore::RationalTime(
                lastCue.range.start() + lastCue.range.duration(), fps),
            QVariant(QString()), ArtifactCore::InterpolationType::Constant);
        textLayer->setText(ArtifactCore::UniString::fromQString(cues.front().text));
        if (!warnings.isEmpty()) {
          QMessageBox::information(this, QStringLiteral("Subtitle Import"),
                                   warnings.join(QStringLiteral("\n")));
        }
      });
      add(QStringLiteral("Export Selected Text Keyframes as SRT/WebVTT..."), [this]() {
        const auto compNow = currentComposition();
        if (!compNow || !controller_ || controller_->selectedLayerId().isNil()) {
          QMessageBox::information(this, QStringLiteral("Subtitle Export"),
                                   QStringLiteral("Select a Text Layer first."));
          return;
        }
        const auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(
            compNow->layerById(controller_->selectedLayerId()));
        if (!textLayer) {
          QMessageBox::information(this, QStringLiteral("Subtitle Export"),
                                   QStringLiteral("The selected layer is not a Text Layer."));
          return;
        }
        const auto frames = textLayer->sourceTextKeyframeFrames();
        if (frames.isEmpty()) {
          QMessageBox::information(this, QStringLiteral("Subtitle Export"),
                                   QStringLiteral("The selected Text Layer has no Source Text keyframes."));
          return;
        }
        const QString path = QFileDialog::getSaveFileName(
            this, QStringLiteral("Export Text Keyframes"), QString(),
            QStringLiteral("SubRip subtitles (*.srt);;WebVTT (*.vtt)"));
        if (path.isEmpty()) {
          return;
        }
        const double fps = safeCompositionFrameRate(compNow);
        const auto timeBase = ArtifactCore::NLE::TimeBase{
            1, static_cast<int32_t>(std::llround(fps)), false};
        QVector<ArtifactCore::NLE::SubtitleCue> cues;
        for (qsizetype index = 0; index < frames.size(); ++index) {
          const qint64 start = frames.at(index);
          const qint64 next = index + 1 < frames.size()
                                  ? frames.at(index + 1)
                                  : start + std::max<qint64>(1, static_cast<qint64>(std::ceil(fps)));
          const QString text = textLayer->sourceTextAtFrame(start).trimmed();
          if (text.isEmpty() || next <= start) {
            continue;
          }
          ArtifactCore::NLE::SubtitleCue cue;
          cue.range = ArtifactCore::FrameRange::fromDuration(start, next - start);
          cue.text = text;
          cues.append(std::move(cue));
        }
        const bool webVtt = QFileInfo(path).suffix().compare(QStringLiteral("vtt"),
                                                              Qt::CaseInsensitive) == 0;
        const QString output = webVtt
                                   ? ArtifactCore::NLE::OtioAdapter::exportWebVtt(cues, timeBase)
                                   : ArtifactCore::NLE::OtioAdapter::exportSrt(cues, timeBase);
        QFile outputFile(path);
        if (!outputFile.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
            outputFile.write(output.toUtf8()) != output.toUtf8().size()) {
          QMessageBox::warning(this, QStringLiteral("Subtitle Export"),
                               QStringLiteral("Could not write the subtitle file."));
        }
      });
      add(QStringLiteral("New Null Layer"), [this]() {
        auto *service = ArtifactProjectService::instance();
        const auto compNow = currentComposition();
        if (!service || !compNow) {
          return;
        }
        ArtifactNullLayerInitParams params(QStringLiteral("Null 1"));
        const QSize compSize = compNow->settings().compositionSize();
        params.setWidth(compSize.width());
        params.setHeight(compSize.height());
        service->addLayerToCurrentComposition(params);
      });
      add(QStringLiteral("New Adjustment Layer"), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        ArtifactLayerInitParams params(QStringLiteral("Adjustment Layer 1"),
                                       LayerType::Adjustment);
        service->addLayerToCurrentComposition(params);
      });
      add(QStringLiteral("New Noise Layer..."), [this]() {
        auto *service = ArtifactProjectService::instance();
        const auto compNow = currentComposition();
        if (!service || !compNow) {
          return;
        }
        CreateNoiseLayerDialog dialog(this);
        const QSize compSize = compNow->settings().compositionSize();
        dialog.setCompositionSize(compSize.width(), compSize.height());
        if (dialog.exec() != QDialog::Accepted) {
          return;
        }
        ArtifactNoiseLayerInitParams params(dialog.layerName().isEmpty()
                                                ? QStringLiteral("Noise Layer 1")
                                                : dialog.layerName());
        params.setWidth(dialog.width());
        params.setHeight(dialog.height());
        params.setSeed(dialog.seed());
        params.setKind(dialog.kind());
        service->addLayerToCurrentComposition(params);
      });
      const auto addNoisePreset = [this, &add](const QString& label,
                                         ArtifactCore::ProceduralTexturePreset preset) {
        add(label, [this, preset]() {
          auto *service = ArtifactProjectService::instance();
          const auto compNow = currentComposition();
          if (!service || !compNow) {
            return;
          }
          ArtifactNoiseLayerInitParams params(QStringLiteral("Noise Layer 1"));
          const QSize compSize = compNow->settings().compositionSize();
          params.setWidth(compSize.width());
          params.setHeight(compSize.height());
          params.setPreset(preset);
          service->addLayerToCurrentComposition(params);
        });
      };
      addNoisePreset(QStringLiteral("Noise: Marble"), ArtifactCore::ProceduralTexturePreset::Marble);
      addNoisePreset(QStringLiteral("Noise: Clouds"), ArtifactCore::ProceduralTexturePreset::Clouds);
      addNoisePreset(QStringLiteral("Noise: Cellular"), ArtifactCore::ProceduralTexturePreset::Cellular);
      addNoisePreset(QStringLiteral("Noise: Fabric"), ArtifactCore::ProceduralTexturePreset::Fabric);
      addNoisePreset(QStringLiteral("Noise: Terrain"), ArtifactCore::ProceduralTexturePreset::Terrain);
      addNoisePreset(QStringLiteral("Noise: Metal"), ArtifactCore::ProceduralTexturePreset::Metal);
      add(QStringLiteral("New Camera Layer"), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        CreateCameraLayerDialog dialog(this);
        dialog.setModal(true);
        if (dialog.exec() != QDialog::Accepted) {
          return;
        }

        ArtifactCameraLayerInitParams params;
        params.setName(UniString(dialog.cameraName().trimmed().isEmpty()
                                     ? QStringLiteral("Camera 1")
                                     : dialog.cameraName()));

        service->addLayerToCurrentComposition(params);

        auto* selectionManager = ArtifactLayerSelectionManager::instance();
        const ArtifactCameraLayerPtr camera =
            selectionManager
                ? ArtifactCore::dynamicPointerCast<ArtifactCameraLayer>(
                      selectionManager->currentLayer())
                : ArtifactCameraLayerPtr{};
        if (!camera) {
          return;
        }

        camera->setZoom(dialog.zoom());
        camera->setFocusDistance(dialog.focusDistance());
        camera->setAperture(dialog.apertureF());
        camera->setDepthOfField(dialog.depthOfFieldEnabled());
        camera->setMotionBlur(dialog.motionBlur());
        camera->setBlurAmount(dialog.blurAmount());
        camera->setUseManualFov(true);
        camera->setFov(dialog.fov());
        camera->setLocked(dialog.cameraLocked());
      });
      add(QStringLiteral("New Light Layer"), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        CreateLightLayerDialog dialog(this);
        if (dialog.exec() != QDialog::Accepted) {
          return;
        }
        ArtifactLayerInitParams params(
            dialog.lightName().isEmpty() ? QStringLiteral("Light 1") : dialog.lightName(),
                                       LayerType::Light);
        service->addLayerToCurrentComposition(params);
        auto* selectionManager = ArtifactLayerSelectionManager::instance();
        const auto light = selectionManager
            ? ArtifactCore::dynamicPointerCast<ArtifactLightLayer>(selectionManager->currentLayer())
            : ArtifactLightLayerPtr{};
        if (light) {
          dialog.applyTo(*light);
        }
      });
      add(QStringLiteral("New Environment Map Layer..."), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        const QString hdriPath = QFileDialog::getOpenFileName(
            this, QStringLiteral("Choose HDR Environment"), QString(),
            QStringLiteral("HDR Environment Maps (*.hdr *.exr);;Radiance HDR (*.hdr);;OpenEXR (*.exr);;All Files (*.*)"));
        if (hdriPath.isEmpty()) {
          return;
        }
        ArtifactEnvironmentMapLayerInitParams params(
            QStringLiteral("Environment Map 1"));
        params.setHdriPath(hdriPath);
        service->addLayerToCurrentComposition(params);
        if (controller_) {
          controller_->markRenderDirty();
        }
      }, svc && comp);
      add(QStringLiteral("New 3D Plane Layer"), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        ArtifactFixedGeometry3DLayerInitParams params(QStringLiteral("3D Plane 1"),
                                                      FixedGeometry3D::Plane);
        service->addLayerToCurrentComposition(params);
        if (controller_) {
          controller_->markRenderDirty();
        }
      });
      add(QStringLiteral("New 3D Box Layer"), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        ArtifactFixedGeometry3DLayerInitParams params(QStringLiteral("3D Box 1"),
                                                      FixedGeometry3D::Cube);
        service->addLayerToCurrentComposition(params);
        if (controller_) {
          controller_->markRenderDirty();
        }
      });
      add(QStringLiteral("New 3D Sphere Layer"), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        ArtifactFixedGeometry3DLayerInitParams params(QStringLiteral("3D Sphere 1"),
                                                      FixedGeometry3D::Sphere);
        service->addLayerToCurrentComposition(params);
        if (controller_) {
          controller_->markRenderDirty();
        }
      });
      add(QStringLiteral("New 3D Cylinder Layer"), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        ArtifactFixedGeometry3DLayerInitParams params(QStringLiteral("3D Cylinder 1"),
                                                      FixedGeometry3D::Cylinder);
        service->addLayerToCurrentComposition(params);
        if (controller_) {
          controller_->markRenderDirty();
        }
      });
      add(QStringLiteral("New 3D Cone Layer"), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        ArtifactFixedGeometry3DLayerInitParams params(QStringLiteral("3D Cone 1"),
                                                      FixedGeometry3D::Cone);
        service->addLayerToCurrentComposition(params);
        if (controller_) {
          controller_->markRenderDirty();
        }
      });
      add(QStringLiteral("New 3D Torus Layer"), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        ArtifactFixedGeometry3DLayerInitParams params(QStringLiteral("3D Torus 1"),
                                                      FixedGeometry3D::Torus);
        service->addLayerToCurrentComposition(params);
        if (controller_) {
          controller_->markRenderDirty();
        }
      });
      add(QStringLiteral("New 3D Capsule Layer"), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        ArtifactFixedGeometry3DLayerInitParams params(QStringLiteral("3D Capsule 1"),
                                                      FixedGeometry3D::Capsule);
        service->addLayerToCurrentComposition(params);
        if (controller_) {
          controller_->markRenderDirty();
        }
      });
      add(QStringLiteral("New 3D Pyramid Layer"), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        ArtifactFixedGeometry3DLayerInitParams params(QStringLiteral("3D Pyramid 1"),
                                                      FixedGeometry3D::Pyramid);
        service->addLayerToCurrentComposition(params);
        if (controller_) {
          controller_->markRenderDirty();
        }
      });
      add(QStringLiteral("New SVG Layer..."), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        const QString filePath = QFileDialog::getOpenFileName(
            this, QStringLiteral("SVGを選択"), QString(),
            QStringLiteral("SVG (*.svg);;All Files (*.*)"));
        if (filePath.isEmpty()) {
          return;
        }
        if (!filePath.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive)) {
          QMessageBox::warning(this, QStringLiteral("Layer"),
                               QStringLiteral("SVG ファイルを選択してください。"));
          return;
        }
        QSvgRenderer validator(filePath);
        if (!validator.isValid()) {
          QMessageBox::warning(this, QStringLiteral("Layer"),
                               QStringLiteral("SVG を読み込めませんでした。"));
          return;
        }
        const QString layerName =
            QFileInfo(filePath).completeBaseName().isEmpty()
                ? QStringLiteral("SVG 1")
                : QFileInfo(filePath).completeBaseName();
        service->importAssetsFromPathsAsync(QStringList{filePath},
                                           [this, service, layerName, filePath](QStringList importedPaths) {
                                             if (!service || importedPaths.isEmpty()) {
                                               return;
                                             }
                                             ArtifactSvgInitParams params(layerName);
                                             params.setSvgPath(importedPaths.first());
                                             service->addLayerToCurrentComposition(params);
                                             if (controller_) {
                                               controller_->markRenderDirty();
                                             }
                                           });
      });
      add(QStringLiteral("New Image Layer..."), [this]() {
        auto *service = ArtifactProjectService::instance();
        if (!service) {
          return;
        }
        // 単体画像は OIIO 経由で EXR/DPX/PSD も読めるため、QImageReader の
        // canRead() で弾かず、Core の能力表を受理条件にする。
        const QString imagePatterns = ArtifactCore::FileTypeDetector::suffixPatterns(
            ArtifactCore::FileCapability::StillImage);
        const QString filePath = QFileDialog::getOpenFileName(
            this, QStringLiteral("画像を選択"), QString(),
            QStringLiteral("Images (%1);;All Files (*.*)").arg(imagePatterns));
        if (filePath.isEmpty()) {
          return;
        }
        if (!ArtifactCore::FileTypeDetector::supports(
                QFileInfo(filePath).suffix(),
                ArtifactCore::FileCapability::StillImage)) {
          QMessageBox::warning(this, QStringLiteral("Layer"),
                               QStringLiteral("画像を読み込めませんでした。"));
          return;
        }
        const QString layerName =
            QFileInfo(filePath).completeBaseName().isEmpty()
                ? QStringLiteral("Image 1")
                : QFileInfo(filePath).completeBaseName();
        service->importAssetsFromPathsAsync(QStringList{filePath},
                                           [this, service, layerName, filePath](QStringList importedPaths) {
                                             if (!service || importedPaths.isEmpty()) {
                                               return;
                                             }
                                             ArtifactImageInitParams params(layerName);
                                             params.setImagePath(importedPaths.first());
                                             service->addLayerToCurrentComposition(params);
                                             if (controller_) {
                                               controller_->markRenderDirty();
                                             }
                                           });
      });
      addSeparator();
      const bool hasSelectedLayer = !controller_->selectedLayerId().isNil();
      add(QStringLiteral("Focus Selected Layer"), [this]() {
          if (controller_) {
            controller_->focusSelectedLayer();
          }
        }, hasSelectedLayer);
      addSeparator();
      add(QStringLiteral("Reset View"), [this]() {
        if (controller_) controller_->resetView();
      });
      add(QStringLiteral("Zoom Fit"), [this]() {
        if (controller_) controller_->zoomFit();
      });
      add(QStringLiteral("Zoom Fit Selection"), [this]() {
        if (controller_) controller_->zoomFitSelection();
      }, hasSelectedLayer);
      add(QStringLiteral("Zoom Fit Visible"), [this]() {
        if (controller_) controller_->zoomFitVisible();
      });
      add(QStringLiteral("Zoom Fit Work Area"), [this]() {
        if (controller_) controller_->zoomFitWorkArea();
      });
      add(QStringLiteral("Zoom 100%"), [this]() {
        if (controller_) controller_->zoom100();
      });
      // P0-1 Box zoom: cancel an in-flight marquee from the right-click
      // menu if the user lost the cursor or wants to abandon the zoom.
      add(QStringLiteral("Cancel Box Zoom"), [this]() {
        if (controller_) controller_->cancelBoxZoomInteraction();
      }, controller_ && controller_->isBoxZoomInteractionActive());
      // P0-2 Tumble pivot clear path.
      add(QStringLiteral("Clear Tumble Pivot"), [this]() {
        if (controller_) controller_->clearTumblePivot();
      }, controller_ && controller_->isTumblePivotOverrideEnabled());
      // P0-3a IRR toggle entry. The right-click menu does not own drag;
      // press+drag remains the canonical way to draw the rectangle.
      add(QStringLiteral("Clear Interactive Render Region"), [this]() {
        if (controller_) controller_->clearInteractiveRenderRegion();
      }, controller_ && controller_->isInteractiveRenderRegionActive());
      addSeparator();
      add(QStringLiteral("Paste Layers Here"), pasteLayersHere,
          clipboardHasLayerData);
      addSeparator();
      add(QStringLiteral("Command Palette"), [this]() { showCommandPalette(); });
    }

    if (selectedCount > 0) {
      addSeparator();
      const auto arrangeHasSelection = selectedCount > 0;
      add(QStringLiteral("Compにフィット"),
          [this, ctrl = controller_]() {
            if (ctrl) ctrl->fitSelectedToComp(Artifact::ArrangeFitMode::Fit);
          },
          arrangeHasSelection);
      add(QStringLiteral("Compにフィル"),
          [this, ctrl = controller_]() {
            if (ctrl) ctrl->fitSelectedToComp(Artifact::ArrangeFitMode::Fill);
          },
          arrangeHasSelection);
      add(QStringLiteral("Compにストレッチ"),
          [this, ctrl = controller_]() {
            if (ctrl) ctrl->fitSelectedToComp(Artifact::ArrangeFitMode::Stretch);
          },
          arrangeHasSelection);
      add(QStringLiteral("整列: 左"),
          [this, ctrl = controller_]() {
            if (ctrl) ctrl->alignSelectedLayers(Artifact::ArrangeAlignMode::Left);
          },
          arrangeHasSelection);
      add(QStringLiteral("整列: 中央（横）"),
          [this, ctrl = controller_]() {
            if (ctrl) ctrl->alignSelectedLayers(Artifact::ArrangeAlignMode::CenterH);
          },
          arrangeHasSelection);
      add(QStringLiteral("整列: 右"),
          [this, ctrl = controller_]() {
            if (ctrl) ctrl->alignSelectedLayers(Artifact::ArrangeAlignMode::Right);
          },
          arrangeHasSelection);
      add(QStringLiteral("整列: 上"),
          [this, ctrl = controller_]() {
            if (ctrl) ctrl->alignSelectedLayers(Artifact::ArrangeAlignMode::Top);
          },
          arrangeHasSelection);
      add(QStringLiteral("整列: 中央（縦）"),
          [this, ctrl = controller_]() {
            if (ctrl) ctrl->alignSelectedLayers(Artifact::ArrangeAlignMode::CenterV);
          },
          arrangeHasSelection);
      add(QStringLiteral("整列: 下"),
          [this, ctrl = controller_]() {
            if (ctrl) ctrl->alignSelectedLayers(Artifact::ArrangeAlignMode::Bottom);
          },
          arrangeHasSelection);
      add(QStringLiteral("等間隔: 横"),
          [this, ctrl = controller_]() {
            if (ctrl) ctrl->distributeSelectedLayers(
                Artifact::ArrangeDistributeAxis::Horizontal);
          },
          selectedCount >= 3);
      add(QStringLiteral("等間隔: 縦"),
          [this, ctrl = controller_]() {
            if (ctrl) ctrl->distributeSelectedLayers(
                Artifact::ArrangeDistributeAxis::Vertical);
          },
          selectedCount >= 3);
    }
    if (controller_ && controller_->selectedSupportsCrop()) {
      addSeparator();
      add(QStringLiteral("クロップ編集モード"),
          [this, ctrl = controller_]() {
            if (ctrl) ctrl->setContentEditMode(!ctrl->contentEditMode());
          },
          true);
      add(QStringLiteral("クロップをリセット"),
          [this, ctrl = controller_]() {
            if (ctrl) ctrl->resetSelectedCrop();
          },
          true);
    }

    viewportOverlayActions_ = actions;
    viewportOverlayEnabledStates_ = enabledStates;
    controller_->showContextMenuOverlay(
        ArtifactCore::Coordinates::screenLogicalPointFromQPointF(viewportPos),
        items, title, subtitle, enabledStates);
  }

  void updateViewportCursor(const QPointF &pos) {
    if (!controller_ || spacePressed_) {
      return;
    }
    auto *app = ArtifactApplicationManager::instance();
    auto *toolManager = app ? app->toolManager() : nullptr;
    const ToolType activeTool =
        toolManager ? toolManager->activeTool() : ToolType::Selection;
    const Qt::CursorShape cursorShape =
        controller_->cursorShapeForViewportPos(
            ArtifactCore::Coordinates::screenLogicalPointFromQPointF(pos));
    if (activeTool == ToolType::Pen && cursorShape == Qt::CrossCursor) {
      setCursor(makeMaskAddCursor());
      return;
    }
    setCursor(cursorShape);
  }

  void enqueueDroppedAssets(const QStringList &paths,
                            const QStringList &importedPaths,
                            const QPointF &dropViewportPos = QPointF(),
                            bool hasDropViewportPos = false,
                            Qt::KeyboardModifiers dropModifiers = Qt::NoModifier) {
    ArtifactCore::FileTypeDetector detector;
    // インポート済みリストは連番シーケンスが代表パスへ集約済みのため、
    // そちらを正として列挙する（元パス列挙だとシーケンスが再展開される）。
    const QStringList &effectivePaths =
        importedPaths.isEmpty() ? paths : importedPaths;
    for (const QString &path : effectivePaths) {
      const QFileInfo fi(path);
      PendingDroppedAsset asset;
      asset.originalPath = path;
      asset.layerName = fi.completeBaseName();
      asset.svgShapeFile = isSvgShapeFile(path);
      asset.importedPath =
          resolveImportedAssetPathForSource(path, importedPaths);
      asset.fileType = asset.svgShapeFile ? ArtifactCore::FileType::Image
                                          : detector.detectByExtension(path);
      asset.dropViewportPos = dropViewportPos;
      asset.hasDropViewportPos = hasDropViewportPos;
      asset.dropModifiers = dropModifiers;
      pendingDroppedAssets_.push_back(asset);
    }

    if (!pendingDropTimer_) {
      pendingDropTimer_ = new QTimer(this);
      pendingDropTimer_->setSingleShot(true);
      QObject::connect(pendingDropTimer_, &QTimer::timeout, this,
                       [this]() { processPendingDroppedAssets(); });
    }
    if (!pendingDropTimer_->isActive()) {
      pendingDropTimer_->start(0);
    }
  }

  void importDroppedPaths(const QStringList &paths,
                          const QPointF &dropViewportPos = QPointF(),
                          bool hasDropViewportPos = false,
                          Qt::KeyboardModifiers dropModifiers = Qt::NoModifier) {
    auto *svc = ArtifactProjectService::instance();
    if (!svc || paths.isEmpty()) {
      return;
    }
    QPointer<CompositionViewport> self(this);
    svc->importAssetsFromPathsAsync(
        paths, [self, paths, dropViewportPos, hasDropViewportPos,
                dropModifiers](const QStringList &importedPaths) mutable {
          if (self) {
            self->enqueueDroppedAssets(paths, importedPaths, dropViewportPos,
                                       hasDropViewportPos, dropModifiers);
          }
        });
  }

  void importDroppedTemplate(const QString &fileName) {
    if (fileName.isEmpty()) return;
    auto *service = ArtifactProjectService::instance();
    const auto composition = service ? service->currentComposition().lock()
                                     : ArtifactCompositionPtr{};
    if (!composition) return;
    ArtifactTemplateLibrary library;
    QString error;
    const auto document = library.load(fileName, &error);
    if (document.name.isEmpty() && document.layerSnapshots.isEmpty()) return;
    auto *undoManager = UndoManager::instance();
    if (!undoManager) {
      document.appendToComposition(*composition);
      return;
    }
    const auto layers = document.instantiateLayers();
    auto macro = std::make_unique<MacroUndoCommand>(
        QStringLiteral("Import Template"));
    bool hasImportableLayers = false;
    for (auto it = layers.crbegin(); it != layers.crend(); ++it) {
      if (*it) {
        hasImportableLayers = true;
        macro->addChild(std::make_unique<AddLayerCommand>(
            composition, *it, true));
      }
    }
    if (!hasImportableLayers) {
      return;
    }
    if (!undoManager->push(std::move(macro))) {
      return;
    }
  }

  // Single-image drop onto an image layer replaces its source in place.
  bool tryReplaceImageLayerSource(const PendingDroppedAsset &asset) {
    if (!controller_ || !asset.hasDropViewportPos) {
      return false;
    }
    const LayerID hitId = controller_->layerAtViewportPos(
        ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
            asset.dropViewportPos));
    if (hitId.isNil()) {
      return false;
    }
    auto *svc = ArtifactProjectService::instance();
    const auto comp =
        svc ? svc->currentComposition().lock() : ArtifactCompositionPtr{};
    const auto layer =
        comp ? comp->layerById(hitId) : ArtifactAbstractLayerPtr{};
    const auto imageLayer =
        layer ? ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer)
              : ArtifactCore::SharedPtr<ArtifactImageLayer>{};
    if (!imageLayer || imageLayer->isLocked() ||
        imageLayer->isSelectionLocked()) {
      return false;
    }
    const QString before = imageLayer->sourcePath();
    const QString after = asset.importedPath.isEmpty() ? asset.originalPath
                                                       : asset.importedPath;
    if (after.isEmpty() || before == after) {
      return false;
    }
    auto *undoManager = UndoManager::instance();
    auto command =
        std::make_unique<ImageSourceReplaceCommand>(
            imageLayer, before, after,
            asset.dropModifiers.testFlag(Qt::ShiftModifier));
    bool pushed = undoManager == nullptr;
    if (undoManager) {
      pushed = undoManager->push(std::move(command));
    }
    if (!pushed) {
      return false;
    }
    const bool resetPlacement =
        asset.dropModifiers.testFlag(Qt::ShiftModifier);
    controller_->setInfoOverlayText(
        QStringLiteral("Replace"),
        resetPlacement
            ? QStringLiteral("画像ソースを差し替え（Shift: サイズ・位置をリセット）")
            : QStringLiteral("画像ソースを差し替え（サイズ・位置を維持）"));
    return true;
  }

  void processPendingDroppedAssets() {
    if (processingDroppedAssets_) {
      return;
    }

    auto *svc = ArtifactProjectService::instance();
    if (!svc || pendingDroppedAssets_.empty()) {
      pendingDroppedAssets_.clear();
      processingDroppedAssets_ = false;
      return;
    }

    processingDroppedAssets_ = true;
    constexpr int kAssetsPerTick = 2;
    int processed = 0;
    const bool singleDrop = pendingDroppedAssets_.size() == 1;

    while (processed < kAssetsPerTick && !pendingDroppedAssets_.empty()) {
      const PendingDroppedAsset asset = pendingDroppedAssets_.front();
      pendingDroppedAssets_.pop_front();
      ++processed;
      const bool shouldSelectThisLayer = pendingDroppedAssets_.empty();

      using FT = ArtifactCore::FileType;
      if (asset.svgShapeFile) {
        ArtifactSvgInitParams params(asset.layerName);
        params.setSvgPath(asset.importedPath);
        svc->addLayerToCurrentComposition(params, shouldSelectThisLayer);
      } else if (asset.fileType == FT::Image) {
        if (singleDrop && tryReplaceImageLayerSource(asset)) {
          continue;
        }
        ArtifactImageInitParams params(asset.layerName);
        params.setImagePath(asset.importedPath);
        svc->addLayerToCurrentComposition(params, shouldSelectThisLayer);
      } else if (asset.fileType == FT::Audio) {
        ArtifactAudioInitParams params(asset.layerName);
        params.setAudioPath(asset.importedPath);
        svc->addLayerToCurrentComposition(params, shouldSelectThisLayer);
      } else if (asset.fileType == FT::Video) {
        ArtifactVideoInitParams params(asset.layerName);
        params.setVideoPath(asset.importedPath);
        svc->addLayerToCurrentComposition(params, shouldSelectThisLayer);
      } else if (asset.fileType == FT::Model3D) {
        ArtifactModel3DLayerInitParams params(asset.layerName);
        params.setModelPath(asset.importedPath);
        svc->addLayerToCurrentComposition(params, shouldSelectThisLayer);
      } else {
        ArtifactImageInitParams params(asset.layerName);
        params.setImagePath(asset.importedPath);
        svc->addLayerToCurrentComposition(params, shouldSelectThisLayer);
      }
    }

    processingDroppedAssets_ = false;
    if (!pendingDroppedAssets_.empty() && pendingDropTimer_) {
      pendingDropTimer_->start(0);
    }
  }

protected:
  void showEvent(QShowEvent *event) override {
    QWidget::showEvent(event);
    qInfo() << "[CompositionEditor][ShowEvent]"
            << "visible=" << isVisible()
            << "minimized=" << window()->isMinimized()
            << "winId=" << static_cast<quintptr>(winId())
            << "controller=" << controller_;
    if (controller_) {
      scheduleViewportReadinessCheck(QStringLiteral("show-event"), 16);
      if (!controller_->isInitialized()) {
        scheduleViewportInitializationRetry();
      }
    }
  }

  void paintEvent(QPaintEvent *) override {
    // Rendering is driven by QTimer in the controller.
    // With WA_PaintOnScreen the backing store is bypassed.
    // Ghost overlays are now composited in the Diligent render pass.
  }

  // --- D&D: アセットブラウザ → コンポジションエディタ ---
  void dragEnterEvent(QDragEnterEvent *event) override {
    if (event->mimeData()->hasFormat("application/x-artifact-template")) {
      event->acceptProposedAction();
      return;
    }
    if (event->mimeData()->hasUrls()) {
      const auto urls = event->mimeData()->urls();
      // フォルダは弾く
      for (const auto &url : urls) {
        if (url.isLocalFile() && !QFileInfo(url.toLocalFile()).isDir()) {
          event->acceptProposedAction();
          dropOverlayVisible_ = true;
          updateDropLabel(urls);
          updateDropPreview(urls, event->position());
          return;
        }
      }
    }
    event->ignore();
  }

  void dragMoveEvent(QDragMoveEvent *event) override {
    if (event->mimeData()->hasFormat("application/x-artifact-template")) {
      event->acceptProposedAction();
      return;
    }
    if (dropOverlayVisible_) {
      updateDropPreview(event->mimeData()->urls(), event->position());
      event->acceptProposedAction();
    } else {
      event->ignore();
    }
  }

  void dragLeaveEvent(QDragLeaveEvent *event) override {
    clearDropPreview();
    QWidget::dragLeaveEvent(event);
  }

  void dropEvent(QDropEvent *event) override {
    clearDropPreview();

    if (event->mimeData()->hasFormat("application/x-artifact-template")) {
      importDroppedTemplate(QString::fromUtf8(
          event->mimeData()->data("application/x-artifact-template")));
      event->acceptProposedAction();
      return;
    }

    if (!event->mimeData()->hasUrls()) {
      event->ignore();
      return;
    }

    const auto urls = event->mimeData()->urls();
    QStringList paths;
    for (const auto &url : urls) {
      if (!url.isLocalFile())
        continue;
      const QString path = url.toLocalFile();
      const QFileInfo fi(path);
      if (!fi.exists() || fi.isDir())
        continue;
      paths.append(path);
    }

    if (paths.isEmpty()) {
      event->ignore();
      return;
    }

    importDroppedPaths(paths, event->position(), true,
                       event->keyboardModifiers());
    event->acceptProposedAction();
  }

  void hideEvent(QHideEvent *event) override {
    restoreTemporarySolo();
    restoreTemporaryPlayback();
    const bool controllerDragActive =
        isSpatialGizmoDragging() || nativeControllerDragActive_;
    isPanning_ = false;
    isPanningWithMiddle_ = false;
    isAltOrbiting_ = false;
    isAltZooming_ = false;
    nativePointerCaptureActive_ = false;
    nativeControllerDragActive_ = false;
    // A lost focus or hidden viewport must not leave the look drag latched.
    viewportNavigationLooking_ = false;
    viewportNavigationLookSampleValid_ = false;
    panMomentumActive_ = false;
    panVelocityPerMs_ = {};
    if (controller_) {
      const bool gizmoCancelled = controller_->cancelGizmoInteraction();
      if (controllerDragActive && !gizmoCancelled) {
        controller_->handleMouseRelease();
      }
      controller_->finishViewportInteraction();
    }
    clearNavigationFeedback();
    if (controller_) {
      controller_->stop();
    }
    QWidget::hideEvent(event);
  }

  void focusOutEvent(QFocusEvent *event) override {
    restoreTemporarySolo();
    finishEffectDrag(false);
    restoreTemporaryPlayback();
    const bool controllerDragActive =
        isSpatialGizmoDragging() || nativeControllerDragActive_;
    isPanning_ = false;
    isPanningWithMiddle_ = false;
    isAltOrbiting_ = false;
    isAltZooming_ = false;
    nativePointerCaptureActive_ = false;
    nativeControllerDragActive_ = false;
    // A lost focus or hidden viewport must not leave the look drag latched.
    viewportNavigationLooking_ = false;
    viewportNavigationLookSampleValid_ = false;
    panMomentumActive_ = false;
    panVelocityPerMs_ = {};
    if (controller_) {
      const bool gizmoCancelled = controller_->cancelGizmoInteraction();
      if (controllerDragActive && !gizmoCancelled) {
        controller_->handleMouseRelease();
      }
      controller_->finishViewportInteraction();
    }
    clearNavigationFeedback();
    QWidget::focusOutEvent(event);
  }

  void resizeEvent(QResizeEvent *event) override {
    QWidget::resizeEvent(event);
    if (resizeCallback_) {
      resizeCallback_();
    }
    if (!controller_) {
      return;
    }

    if (!controller_->isInitialized()) {
      pendingResizeSize_ = event->size();
      resizePending_ = true;
      scheduleViewportReadinessCheck(QStringLiteral("resize-uninitialized"), 32);
      return;
    }

    if (controller_->isInitialized()) {
      controller_->setViewportSize(
          ArtifactCore::Coordinates::screenLogicalExtent(
              static_cast<float>(event->size().width()),
              static_cast<float>(event->size().height())));
      pendingResizeSize_ = event->size();
      resizePending_ = true;
      if (resizeDebounceTimer_) {
        resizeDebounceTimer_->stop();
        resizeDebounceTimer_->start(32);
      }
      // Render is deferred to the debounce timer — no immediate
      // renderOneFrame() to avoid redundant work during continuous resize.
    }
  }

  bool event(QEvent *event) override {
    if (event && effectDrag_ &&
        (event->type() == QEvent::WindowDeactivate ||
         event->type() == QEvent::Hide ||
         event->type() == QEvent::UngrabMouse)) {
      finishEffectDrag(false);
    }
    if (event &&
        (event->type() == QEvent::WindowDeactivate ||
         event->type() == QEvent::ApplicationDeactivate ||
         event->type() == QEvent::Hide ||
         event->type() == QEvent::UngrabMouse) &&
        (isPanning_ || isAltOrbiting_ || isAltZooming_ ||
         isSpatialGizmoDragging() || nativePointerCaptureActive_ ||
         nativeControllerDragActive_)) {
      const bool controllerDragActive =
          isSpatialGizmoDragging() || nativeControllerDragActive_;
      isPanning_ = false;
      isPanningWithMiddle_ = false;
      isAltOrbiting_ = false;
      isAltZooming_ = false;
      nativePointerCaptureActive_ = false;
      nativeControllerDragActive_ = false;
      panMomentumActive_ = false;
      panVelocityPerMs_ = {};
      clearNavigationFeedback();
      if (didSpacePan_) {
        ArtifactAudioScrubController::instance().stopScrub();
        didSpacePan_ = false;
      }
      if (controller_) {
        const bool gizmoCancelled = controller_->cancelGizmoInteraction();
        if (controllerDragActive && !gizmoCancelled) {
          controller_->handleMouseRelease();
        }
        controller_->finishViewportInteraction();
      }
      if (event->type() != QEvent::UngrabMouse &&
          QWidget::mouseGrabber() == this) {
        releaseMouse();
      }
#ifdef Q_OS_WIN
      if (GetCapture() == reinterpret_cast<HWND>(winId())) {
        ReleaseCapture();
      }
#endif
      unsetCursor();
    }
    const bool handled = QWidget::event(event);

    if (!controller_ || !event) {
      return handled;
    }

    switch (event->type()) {
    case QEvent::Show:
      scheduleViewportReadinessCheck(QStringLiteral("event-show"), 16);
      break;
    case QEvent::WinIdChange:
      resetSwapChainReadinessTracking();
      scheduleViewportReadinessCheck(QStringLiteral("event-winid-change"), 0);
      break;
    case QEvent::PlatformSurface:
      resetSwapChainReadinessTracking();
      scheduleViewportReadinessCheck(QStringLiteral("event-platform-surface"),
                                     16);
      break;
    case QEvent::ActivationChange:
      if (window() && window()->isActiveWindow()) {
        scheduleViewportReadinessCheck(QStringLiteral("event-activation"), 0);
      }
      break;
    case QEvent::WindowStateChange:
      if (!window() || !window()->isMinimized()) {
        scheduleViewportReadinessCheck(QStringLiteral("event-window-state"), 16);
      }
      break;
    default:
      break;
    }

    return handled;
  }

  void enterEvent(QEnterEvent *event) override {
    QWidget::enterEvent(event);
  }

  void focusInEvent(QFocusEvent *event) override {
    if (activatedCallback_) {
      activatedCallback_();
    }
    QWidget::focusInEvent(event);
  }

  void wheelEvent(QWheelEvent *event) override {
    if (controller_ && controller_->isPieMenuOverlayVisible())
      return; // Block while menu open

    if (!controller_) {
      return;
    }

    // Fly / Walk: the wheel is the speed control. Viewport zoom is not
    // visible while the free camera owns the view, so repurposing it here
    // gives the gesture a meaning instead of silently changing restore state.
    if (viewportNavigationActive() && event->angleDelta().y() != 0) {
      const float steps =
          static_cast<float>(event->angleDelta().y()) / 120.0f;
      const float next = std::clamp(
          controller_->viewportNavigationSpeedScale() *
              std::pow(1.25f, steps),
          0.1f, 8.0f);
      controller_->setViewportNavigationSpeedScale(next);
      // Repaint the shared navigation chip; it reads the speed live instead of
      // borrowing the controller info overlay (which other features own).
      setNavigationFeedback(NavigationFeedbackMode::None);
      event->accept();
      return;
    }

    panMomentumActive_ = false;
    panVelocityPerMs_ = {};

    if (activatedCallback_) {
      activatedCallback_();
    }

    controller_->notifyViewportInteractionActivity();

    const auto modifiers = event->modifiers();
    const QPointF angleDelta = event->angleDelta();

    // Wheel over the accessibility magnifier changes its scale instead of
    // zooming the viewport.
    if (controller_->adjustMagnifierScaleAt(
            ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                event->position()),
            static_cast<float>(angleDelta.y()))) {
      if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
        settings->setAccessibilityViewportMagnifierScale(
            controller_->magnifierScale());
      }
      event->accept();
      return;
    }

    if (angleDelta.y() != 0.0 && !modifiers.testFlag(Qt::ShiftModifier) &&
        !modifiers.testFlag(Qt::AltModifier) &&
        !modifiers.testFlag(Qt::ControlModifier)) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && toolManager->activeTool() == ToolType::Rectangle) {
        const float delta = angleDelta.y() > 0.0 ? 2.0f : -2.0f;
        if (controller_->adjustRectangleToolRoundness(delta)) {
          event->accept();
          return;
        }
        if (toolManager &&
            (toolManager->activeTool() == ToolType::Rectangle ||
             toolManager->activeTool() == ToolType::Shape) &&
            controller_->adjustSelectedShapeCornerRadius(delta)) {
          event->accept();
          return;
        }
      }
    }

    const auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()
                                        ->toolManager()
                                  : nullptr;
    if (toolManager && toolManager->activeTool() == ToolType::Puppet &&
        !modifiers.testFlag(Qt::ShiftModifier) &&
        !modifiers.testFlag(Qt::AltModifier) &&
        !modifiers.testFlag(Qt::ControlModifier) && angleDelta.y() != 0.0) {
      const float weightDelta = angleDelta.y() > 0.0 ? 0.05f : -0.05f;
      const auto pointerPhysical =
          ArtifactCore::Coordinates::toScreenPhysical(
              ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                  event->position()),
              static_cast<float>(devicePixelRatioF()));
      if (controller_->adjustSelectedPuppetPinWeightAt(pointerPhysical,
                                                        weightDelta)) {
        event->accept();
        return;
      }
      const float depthDelta = angleDelta.y() > 0.0 ? 0.05f : -0.05f;
      if (controller_->adjustSelectedPuppetPinDepthAt(pointerPhysical,
                                                       depthDelta)) {
        event->accept();
        return;
      }
    }

    if (modifiers.testFlag(Qt::AltModifier) ||
        modifiers.testFlag(Qt::ControlModifier)) {
      // AE Style: Alt/Ctrl + Wheel = Zoom
      if (angleDelta.y() > 0) {
        controller_->zoomInAt(
            ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                event->position()));
      } else if (angleDelta.y() < 0) {
        controller_->zoomOutAt(
            ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                event->position()));
      }
    } else if (modifiers.testFlag(Qt::ShiftModifier)) {
      // AE Style: Shift + Wheel = Horizontal Pan
      // Prefer a real horizontal tilt delta; use vertical wheel input only
      // as a fallback for mice without a horizontal wheel axis.
      const float deltaX = angleDelta.x() != 0.0
          ? static_cast<float>(angleDelta.x())
          : static_cast<float>(angleDelta.y());
      controller_->panBy(
          ArtifactCore::Coordinates::screenLogicalVectorFromQPointF(
              QPointF(deltaX, 0)));
    } else {
      // Wheel without modifier = Zoom (industry-standard default).
      // Previously this panned vertically (AE style), but users expect
      // plain scroll to zoom in composition editors.
      if (angleDelta.y() > 0) {
        controller_->zoomInAt(
            ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                event->position()));
      } else if (angleDelta.y() < 0) {
        controller_->zoomOutAt(
            ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                event->position()));
      }
    }

    setNavigationFeedback(
        modifiers.testFlag(Qt::ShiftModifier)
            ? NavigationFeedbackMode::Pan
            : NavigationFeedbackMode::Zoom,
        true);
    event->accept();
  }

  // Shared double-click handling. The Win32 path needs this too: with
  // WA_PaintOnScreen + WA_NativeWindow, WM_LBUTTONDBLCLK never reaches Qt.
  bool handleViewportDoubleClick(const QPointF &logicalPos,
                                 Qt::KeyboardModifiers modifiers) {
    if (!controller_) {
      return false;
    }
    const auto logical =
        ArtifactCore::Coordinates::screenLogicalPointFromQPointF(logicalPos);
    // Alt+double-click: focus the active camera on the exact 3D hit point.
    // Single Alt+LMB stays orbit; plain double-click keeps its reset/inline
    // edit behavior below.
    if (modifiers.testFlag(Qt::AltModifier) &&
        controller_->focusActiveCameraAtViewportPos(logical)) {
      return true;
    }
    if (controller_->resetHoveredMaskTangent()) {
      return true;
    }
    if (controller_->resetProjectedFrameHandleAt(logical)) {
      return true;
    }
    const auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()
                                        ->toolManager()
                                  : nullptr;
    if (toolManager &&
        (toolManager->activeTool() == ToolType::Rectangle ||
         toolManager->activeTool() == ToolType::Shape) &&
        controller_->resetSelectedShapeCornerRadius()) {
      return true;
    }
    if (toolManager && toolManager->activeTool() == ToolType::Puppet &&
        controller_->resetSelectedPuppetPinRotation()) {
      return true;
    }
    const bool anchorToolActive =
        toolManager && toolManager->activeTool() == ToolType::AnchorPoint;
    if (modifiers.testFlag(Qt::ControlModifier) && anchorToolActive &&
        (controller_->resetSelected3DAnchorToCenter() ||
         controller_->resetSelected2DAnchorToCenter())) {
      return true;
    }
    const auto layerId = controller_->layerAtViewportPos(logical);
    if (!layerId.isNil()) {
      if (const auto comp = currentComposition()) {
        if (auto layer = comp->layerById(layerId)) {
          if (ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer)) {
            editTextLayerInline(this, layer, controller_);
            return true;
          }
        }
      }
      return false;
    }
    controller_->resetView();
    return true;
  }

  void mouseDoubleClickEvent(QMouseEvent *event) override {
    handleViewportDoubleClick(event->position(), event->modifiers());
    event->accept();
  }

  void contextMenuEvent(QContextMenuEvent *event) override {
    if (viewportNavigationActive()) {
      event->accept();
      return;
    }
    if (controller_) {
      controller_->handleMouseMove(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
              event->pos()));
      if (controller_->isColliderEditMode()) {
        QMenu colliderMenu(this);
        QAction *finish = colliderMenu.addAction(
            QStringLiteral("Finish Collider Editing"));
        if (colliderMenu.exec(event->globalPos()) == finish) {
          controller_->setColliderEditMode(false);
        }
        event->accept();
        return;
      }
      QMenu maskMenu(this);
      maskMenu.setTitle(QStringLiteral("Mask Mode"));
      const std::array<std::pair<const char *, int>, 4> modes = {{
          {"Add", 0}, {"Subtract", 1}, {"Intersect", 2}, {"Difference", 3}}};
      bool added = controller_->hasHoveredMaskPath();
      const bool hasVertex = controller_->hasHoveredMaskVertex();
      if (added) for (const auto &[label, mode] : modes) {
        QAction *action = maskMenu.addAction(QString::fromUtf8(label));
        action->setProperty("artifactMaskMode", mode);
      }
      if (added) {
        maskMenu.addSeparator();
        if (hasVertex) {
          QMenu *vertexMenu = maskMenu.addMenu(QStringLiteral("Vertex Type"));
          const std::array<std::pair<const char *, int>, 4> vertexTypes = {{
              {"Corner", 0}, {"Smooth", 1}, {"Continuous", 2},
              {"Broken", 3}}};
          for (const auto &[label, type] : vertexTypes) {
            QAction *action = vertexMenu->addAction(QString::fromUtf8(label));
            action->setProperty("artifactMaskVertexType", type);
          }
        }
        QAction *toggle = maskMenu.addAction(QStringLiteral("Toggle Enabled"));
        toggle->setProperty("artifactMaskAction", QStringLiteral("toggle"));
        QAction *toggleSelected = maskMenu.addAction(
            QStringLiteral("Toggle Enabled on Selected Layers"));
        toggleSelected->setProperty("artifactMaskAction",
                                    QStringLiteral("toggleSelected"));
        QAction *remove = maskMenu.addAction(QStringLiteral("Delete Mask"));
        remove->setProperty("artifactMaskAction", QStringLiteral("delete"));
        QAction *removeSelected = maskMenu.addAction(
            QStringLiteral("Delete Mask on Selected Layers"));
        removeSelected->setProperty("artifactMaskAction",
                                    QStringLiteral("deleteSelected"));
        QAction *lock = maskMenu.addAction(QStringLiteral("Toggle Locked"));
        lock->setProperty("artifactMaskAction", QStringLiteral("lock"));
        QAction *colorPicker = maskMenu.addAction(QStringLiteral("Change Mask Color…"));
        colorPicker->setProperty("artifactMaskAction", QStringLiteral("colorPicker"));
        QAction *duplicate = maskMenu.addAction(QStringLiteral("Duplicate Mask"));
        duplicate->setProperty("artifactMaskAction", QStringLiteral("duplicate"));
        QAction *duplicateSelected = maskMenu.addAction(
            QStringLiteral("Duplicate Mask on Selected Layers"));
        duplicateSelected->setProperty("artifactMaskAction",
                                       QStringLiteral("duplicateSelected"));
        QAction *moveUp = maskMenu.addAction(QStringLiteral("Move Up"));
        moveUp->setProperty("artifactMaskAction", QStringLiteral("up"));
        QAction *moveUpSelected = maskMenu.addAction(
            QStringLiteral("Move Up on Selected Layers"));
        moveUpSelected->setProperty("artifactMaskAction",
                                    QStringLiteral("upSelected"));
        QAction *moveDown = maskMenu.addAction(QStringLiteral("Move Down"));
        moveDown->setProperty("artifactMaskAction", QStringLiteral("down"));
        QAction *moveDownSelected = maskMenu.addAction(
            QStringLiteral("Move Down on Selected Layers"));
        moveDownSelected->setProperty("artifactMaskAction",
                                      QStringLiteral("downSelected"));
        QAction *copy = maskMenu.addAction(QStringLiteral("Copy Mask"));
        copy->setProperty("artifactMaskAction", QStringLiteral("copy"));
        QAction *paste = maskMenu.addAction(QStringLiteral("Paste Mask"));
        paste->setProperty("artifactMaskAction", QStringLiteral("paste"));
        QAction *invert = maskMenu.addAction(QStringLiteral("Toggle Inverted"));
        invert->setProperty("artifactMaskAction", QStringLiteral("invert"));
        QAction *invertSelected = maskMenu.addAction(
            QStringLiteral("Toggle Inverted on Selected Layers"));
        invertSelected->setProperty("artifactMaskAction",
                                    QStringLiteral("invertSelected"));
        QAction *featherIn = maskMenu.addAction(QStringLiteral("Increase Feather"));
        featherIn->setProperty("artifactMaskAction", QStringLiteral("featherIn"));
        QAction *featherInSelected = maskMenu.addAction(
            QStringLiteral("Increase Feather on Selected Layers"));
        featherInSelected->setProperty("artifactMaskAction",
                                       QStringLiteral("featherInSelected"));
        QAction *featherOut = maskMenu.addAction(QStringLiteral("Decrease Feather"));
        featherOut->setProperty("artifactMaskAction", QStringLiteral("featherOut"));
        QAction *featherOutSelected = maskMenu.addAction(
            QStringLiteral("Decrease Feather on Selected Layers"));
        featherOutSelected->setProperty("artifactMaskAction",
                                        QStringLiteral("featherOutSelected"));
        QAction *expand = maskMenu.addAction(QStringLiteral("Expand Mask"));
        expand->setProperty("artifactMaskAction", QStringLiteral("expand"));
        QAction *expandSelected = maskMenu.addAction(
            QStringLiteral("Expand Mask on Selected Layers"));
        expandSelected->setProperty("artifactMaskAction",
                                    QStringLiteral("expandSelected"));
        QAction *contract = maskMenu.addAction(QStringLiteral("Contract Mask"));
        contract->setProperty("artifactMaskAction", QStringLiteral("contract"));
        QAction *contractSelected = maskMenu.addAction(
            QStringLiteral("Contract Mask on Selected Layers"));
        contractSelected->setProperty("artifactMaskAction",
                                     QStringLiteral("contractSelected"));
        QAction *opacityIn = maskMenu.addAction(QStringLiteral("Increase Opacity"));
        opacityIn->setProperty("artifactMaskAction", QStringLiteral("opacityIn"));
        QAction *opacityInSelected = maskMenu.addAction(
            QStringLiteral("Increase Opacity on Selected Layers"));
        opacityInSelected->setProperty("artifactMaskAction",
                                       QStringLiteral("opacityInSelected"));
        QAction *opacityOut = maskMenu.addAction(QStringLiteral("Decrease Opacity"));
        opacityOut->setProperty("artifactMaskAction", QStringLiteral("opacityOut"));
        QAction *opacityOutSelected = maskMenu.addAction(
            QStringLiteral("Decrease Opacity on Selected Layers"));
        opacityOutSelected->setProperty("artifactMaskAction",
                                        QStringLiteral("opacityOutSelected"));
      }
      if (added) {
        QAction *chosen = maskMenu.exec(event->globalPos());
        if (chosen && controller_) {
          if (chosen->property("artifactMaskMode").isValid()) {
            controller_->setHoveredMaskMode(
                chosen->property("artifactMaskMode").toInt());
          } else if (chosen->property("artifactMaskVertexType").isValid()) {
            controller_->setHoveredMaskVertexType(
                chosen->property("artifactMaskVertexType").toInt());
          } else {
            const QString action =
                chosen->property("artifactMaskAction").toString();
            if (action == QStringLiteral("toggle")) {
              controller_->toggleHoveredMaskEnabled();
            } else if (action == QStringLiteral("toggleSelected")) {
              controller_->toggleHoveredMaskEnabledForSelectedLayers();
            } else if (action == QStringLiteral("delete")) {
              controller_->deleteHoveredMask();
            } else if (action == QStringLiteral("deleteSelected")) {
              controller_->deleteHoveredMaskForSelectedLayers();
            } else if (action == QStringLiteral("lock")) {
              controller_->toggleHoveredMaskLocked();
            } else if (action == QStringLiteral("colorPicker")) {
              if (auto *dialog = new ArtifactWidgets::FloatColorPicker(this)) {
                dialog->setWindowTitle(QStringLiteral("Mask Color"));
                dialog->exec();
                const auto c = dialog->getColor();
                controller_->setHoveredMaskColor(c);
                dialog->deleteLater();
              }
            } else if (action == QStringLiteral("duplicate")) {
              controller_->duplicateHoveredMask();
            } else if (action == QStringLiteral("duplicateSelected")) {
              controller_->duplicateHoveredMaskForSelectedLayers();
            } else if (action == QStringLiteral("up")) {
              controller_->moveHoveredMask(-1);
            } else if (action == QStringLiteral("upSelected")) {
              controller_->moveHoveredMaskForSelectedLayers(-1);
            } else if (action == QStringLiteral("down")) {
              controller_->moveHoveredMask(1);
            } else if (action == QStringLiteral("downSelected")) {
              controller_->moveHoveredMaskForSelectedLayers(1);
            } else if (action == QStringLiteral("copy")) {
              controller_->copyHoveredMask();
            } else if (action == QStringLiteral("paste")) {
              controller_->pasteMask();
            } else if (action == QStringLiteral("invert")) {
              controller_->toggleHoveredMaskInverted();
            } else if (action == QStringLiteral("invertSelected")) {
              controller_->toggleHoveredMaskInvertedForSelectedLayers();
            } else if (action == QStringLiteral("featherIn")) {
              controller_->adjustHoveredMaskGeometry(
                  ArtifactCore::Units::LayerLocalLength{5.0f},
                  ArtifactCore::Units::LayerLocalLength{0.0f});
            } else if (action == QStringLiteral("featherInSelected")) {
              controller_->adjustHoveredMaskGeometryForSelectedLayers(
                  ArtifactCore::Units::LayerLocalLength{5.0f},
                  ArtifactCore::Units::LayerLocalLength{0.0f});
            } else if (action == QStringLiteral("featherOut")) {
              controller_->adjustHoveredMaskGeometry(
                  ArtifactCore::Units::LayerLocalLength{-5.0f},
                  ArtifactCore::Units::LayerLocalLength{0.0f});
            } else if (action == QStringLiteral("featherOutSelected")) {
              controller_->adjustHoveredMaskGeometryForSelectedLayers(
                  ArtifactCore::Units::LayerLocalLength{-5.0f},
                  ArtifactCore::Units::LayerLocalLength{0.0f});
            } else if (action == QStringLiteral("expand")) {
              controller_->adjustHoveredMaskGeometry(
                  ArtifactCore::Units::LayerLocalLength{0.0f},
                  ArtifactCore::Units::LayerLocalLength{5.0f});
            } else if (action == QStringLiteral("expandSelected")) {
              controller_->adjustHoveredMaskGeometryForSelectedLayers(
                  ArtifactCore::Units::LayerLocalLength{0.0f},
                  ArtifactCore::Units::LayerLocalLength{5.0f});
            } else if (action == QStringLiteral("contract")) {
              controller_->adjustHoveredMaskGeometry(
                  ArtifactCore::Units::LayerLocalLength{0.0f},
                  ArtifactCore::Units::LayerLocalLength{-5.0f});
            } else if (action == QStringLiteral("contractSelected")) {
              controller_->adjustHoveredMaskGeometryForSelectedLayers(
                  ArtifactCore::Units::LayerLocalLength{0.0f},
                  ArtifactCore::Units::LayerLocalLength{-5.0f});
            } else if (action == QStringLiteral("opacityIn")) {
              controller_->adjustHoveredMaskOpacity(
                  ArtifactCore::Units::OpacityDelta{0.1f});
            } else if (action == QStringLiteral("opacityInSelected")) {
              controller_->adjustHoveredMaskOpacityForSelectedLayers(
                  ArtifactCore::Units::OpacityDelta{0.1f});
            } else if (action == QStringLiteral("opacityOut")) {
              controller_->adjustHoveredMaskOpacity(
                  ArtifactCore::Units::OpacityDelta{-0.1f});
            } else if (action == QStringLiteral("opacityOutSelected")) {
              controller_->adjustHoveredMaskOpacityForSelectedLayers(
                  ArtifactCore::Units::OpacityDelta{-0.1f});
            }
          }
        }
        event->accept();
        return;
      }
      // F6: main-VP custom path vertex menu mirrors the Solo View context
      // menu (Make Smooth/Corner, Open/Close Path). Pending-path creation
      // stays disabled via hasHoveredShapePathVertex().
      if (controller_->hasHoveredShapePathVertex()) {
        QMenu shapeMenu(this);
        QAction *smoothAction = shapeMenu.addAction(
            controller_->hoveredShapePathVertexSmooth()
                ? QStringLiteral("Make Corner")
                : QStringLiteral("Make Smooth"));
        smoothAction->setProperty("artifactShapeAction", QStringLiteral("smooth"));
        QAction *closedAction = shapeMenu.addAction(
            controller_->isSelectedShapePathClosed()
                ? QStringLiteral("Open Path")
                : QStringLiteral("Close Path"));
        closedAction->setProperty("artifactShapeAction", QStringLiteral("closed"));
        if (QAction *chosen = shapeMenu.exec(event->globalPos())) {
          const QString action =
              chosen->property("artifactShapeAction").toString();
          if (action == QStringLiteral("smooth")) {
            controller_->toggleHoveredShapePathSmooth();
          } else if (action == QStringLiteral("closed")) {
            controller_->toggleHoveredShapePathClosed();
          }
        }
        event->accept();
        return;
      }

      const auto hitLayerId = controller_->layerAtViewportPos(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
              event->pos()));
      const bool clickedSelectedLayer =
          !hitLayerId.isNil() && hitLayerId == controller_->selectedLayerId();
      if (clickedSelectedLayer && controller_->canEditCollider()) {
        QMenu colliderMenu(this);
        QAction *edit = colliderMenu.addAction(QStringLiteral("Edit Collider"));
        if (colliderMenu.exec(event->globalPos()) == edit) {
          controller_->setColliderEditMode(true);
        }
        event->accept();
        return;
      }
    }
    showViewportContextMenu(event->pos());
    event->accept();
  }

  struct EffectDrag {
    ArtifactCompositionPtr composition;
    ArtifactAbstractLayerPtr layer;
    ArtifactAbstractEffectPtr effect;
    bool compositionEffect = false;
    EffectScalarGizmoParameter parameter;
    ArtifactCore::UniString effectId;
    ArtifactCore::UniString propertyName;
    ArtifactCore::SharedPtr<ArtifactCore::AbstractProperty> property;
    QVariant baseline;
    QVariant previewValue;
    QVariant presetBaseline;
    double lastX = 0.0;
    double accumulatedDelta = 0.0; // Pointer deltas with per-segment sensitivity applied.
    QString label;
  };
  std::optional<EffectDrag> effectDrag_;
  QLabel *effectDragHandle_ = nullptr;
  QElapsedTimer effectDragReadoutClock_;

  void updateEffectDragHandle(const QVariant &value) {
    const auto &drag = *effectDrag_;
    const double displayValue = value.toDouble() * drag.parameter.displayScale;
    effectDragHandle_->setText(QStringLiteral("%1  %2 %3")
        .arg(drag.label, locale().toString(displayValue, 'g', 12), drag.parameter.displayUnit));
    effectDragHandle_->adjustSize();
    if (effectDragHandle_->isVisible()) {
      effectDragHandle_->move(
          std::min(effectDragHandle_->x(), std::max(0, width() - effectDragHandle_->width())),
          effectDragHandle_->y());
    }
  }

  bool effectDragTargetIsCurrent(const EffectDrag &drag) const {
    const auto composition = currentComposition();
    if (!composition || composition != drag.composition || !drag.effect ||
        !drag.effect->isEnabled()) return false;
    if (drag.compositionEffect) return true;
    return drag.layer && composition->layerById(drag.layer->id()) == drag.layer &&
        drag.layer->getEffect(drag.effectId) == drag.effect;
  }

  bool effectDragTargetIsAttached(const EffectDrag &drag) const {
    if (!effectDragTargetIsCurrent(drag)) return false;
    if (!drag.compositionEffect) return true;
    const auto effects = drag.composition->getEffects();
    return std::find(effects.begin(), effects.end(), drag.effect) != effects.end();
  }

  void writeEffectDragPreview(const EffectDrag &drag, const QVariant &value) {
    if (!drag.effect->setCommonPropertyValue(
            drag.parameter.editablePropertyName, value)) {
      drag.effect->setPropertyValue(drag.propertyName, value);
    }
    drag.property->setValue(value);
    const QString effectId = drag.effectId.toQString();
    if (value == drag.baseline && drag.presetBaseline.isValid() &&
        (effectId == QStringLiteral("directional_glow") ||
         effectId == QStringLiteral("white_balance") ||
         effectId == QStringLiteral("effect.colorcorrection.tint"))) {
      drag.effect->setPropertyValue(
          ArtifactCore::UniString::fromQString(QStringLiteral("Preset")),
          drag.presetBaseline);
    }
    if (drag.layer) drag.layer->setDirty(LayerDirtyFlag::Effect);
    if (controller_) controller_->markRenderDirty();
    update();
  }

  void finishEffectDrag(bool commit) {
    if (!effectDrag_) return;
    auto drag = std::move(*effectDrag_);
    effectDrag_.reset();
    if (effectDragHandle_) effectDragHandle_->hide();
    unsetCursor();
    if (!drag.property) return;
    const auto currentProperty =
        drag.effect->editableProperty(drag.parameter.editablePropertyName);
    if (currentProperty != drag.property) return;
    const auto finalValue = drag.property->getValue();
    if (finalValue != drag.previewValue || finalValue == drag.baseline) return;
    writeEffectDragPreview(drag, drag.baseline);
    if (commit && effectDragTargetIsAttached(drag) &&
        !currentProperty->hasKeyFrames() && !currentProperty->hasExpression() &&
        !currentProperty->hasEnvelopes()) {
      auto *projectService = ArtifactProjectService::instance();
      if (!projectService ||
          projectService->currentComposition().lock() != drag.composition) return;
      if (auto *service = ArtifactEffectService::instance()) {
        if (drag.compositionEffect) {
          service->setCompositionEffectProperty(
              drag.effectId.toQString(),
              drag.parameter.editablePropertyName, finalValue);
        } else if (drag.layer) {
          service->setEffectProperty(
              drag.layer->id(), drag.effectId.toQString(),
              drag.parameter.editablePropertyName, finalValue);
        }
      }
    }
  }

  // P0-1 Box zoom and P0-3a Interactive Render Region both begin from the
  // press itself, but on Windows WA_PaintOnScreen + WA_NativeWindow means the
  // Qt handler never sees it. Keep the begin logic here so the Win32 path and
  // the Qt path can never diverge again. They are split because they sit at
  // different points in the press order: box zoom has an explicit
  // modifier+key binding (Ctrl+Alt+B by default) so it must win over plain
  // Alt+drag orbit, while the IRR handle drag must not steal Alt+orbit.
  bool beginViewportBoxZoomPress(const QPointF &logicalPos, bool leftButton,
                                 bool spaceHeld,
                                 Qt::KeyboardModifiers modifiers) {
    if (!controller_ || !leftButton || spaceHeld) {
      return false;
    }
    const auto binding = ArtifactCore::ShortcutBindings::instance().shortcut(
        ArtifactCore::ShortcutId::ViewBoxZoom);
    const auto bindingKey = QKeyCombination::fromCombined(binding[0]).key();
    QKeyEvent keyProbe(QEvent::KeyPress, bindingKey, modifiers);
    if (!ArtifactCore::ShortcutBindings::instance().matchesInContext(&keyProbe, ArtifactCore::ShortcutId::ViewBoxZoom, QStringLiteral("Viewport.Composition"))) {
      return false;
    }
    return controller_->beginBoxZoomInteraction(
        ArtifactCore::Coordinates::screenLogicalPointFromQPointF(logicalPos));
  }

  bool beginInteractiveRenderRegionPress(const QPointF &logicalPos,
                                         bool leftButton,
                                         Qt::KeyboardModifiers modifiers) {
    if (!controller_ || !leftButton ||
        !controller_->isInteractiveRenderRegionActive()) {
      return false;
    }
    // Alt+drag orbit and Ctrl+Alt work-cursor placement own the gesture in
    // that combination, matching the press order of both input paths.
    if (modifiers.testFlag(Qt::AltModifier)) {
      return false;
    }
    const auto logical =
        ArtifactCore::Coordinates::screenLogicalPointFromQPointF(logicalPos);
    const int handle = controller_->interactiveRenderRegionHandleAt(logical);
    return handle != 0 &&
        controller_->beginInteractiveRenderRegionDrag(handle, logical);
  }

  void mousePressEvent(QMouseEvent *event) override {
    if (effectDrag_) {
      const auto unsupportedModifiers =
          event->modifiers() & ~(Qt::ShiftModifier | Qt::ControlModifier);
      if (event->button() != Qt::LeftButton ||
          unsupportedModifiers != Qt::NoModifier ||
          !effectDragHandle_ || !effectDragHandle_->geometry().contains(event->position().toPoint()) ||
          viewportNavigationActive() || isSpatialGizmoDragging() ||
          (controller_ && controller_->isModalGizmoInteractionActive()) ||
          !effectDragTargetIsCurrent(*effectDrag_)) {
        finishEffectDrag(false);
      } else {
        auto &drag = *effectDrag_;
        const auto property = drag.effect->editableProperty(drag.parameter.editablePropertyName);
        auto *undo = UndoManager::instance();
        const bool mutationAllowed = drag.compositionEffect ||
            (undo && drag.layer && undo->areLayerMutationsAllowed(
                QStringList{drag.layer->id().toQString()}));
        if (!property || property->hasKeyFrames() || property->hasExpression() ||
            property->hasEnvelopes() || !mutationAllowed) {
          finishEffectDrag(false);
        } else {
          drag.property = property;
          drag.baseline = property->getValue();
          const QString effectId = drag.effectId.toQString();
          if (effectId == QStringLiteral("directional_glow") ||
              effectId == QStringLiteral("white_balance") ||
              effectId == QStringLiteral("effect.colorcorrection.tint")) {
            if (const auto preset =
                    drag.effect->editableProperty(QStringLiteral("Preset"))) {
              drag.presetBaseline = preset->getValue();
            }
          }
          drag.previewValue = drag.baseline;
          updateEffectDragHandle(drag.baseline);
          drag.lastX = event->position().x();
          drag.accumulatedDelta = 0.0;
          effectDragReadoutClock_.restart();
          setFocus(Qt::MouseFocusReason);
          setCursor(Qt::SizeHorCursor);
        }
        event->accept();
        return;
      }
    }
    if (viewportNavigationActive() && event &&
        (event->button() == Qt::LeftButton ||
         event->button() == Qt::RightButton ||
         event->button() == Qt::MiddleButton)) {
      viewportNavigationLooking_ = true;
      viewportNavigationLookSampleValid_ = true;
      viewportNavigationLookLastPos_ = event->position();
      setCursor(Qt::SizeAllCursor);
      if (QWidget::mouseGrabber() != this) {
        grabMouse();
      }
      event->accept();
      return;
    }
    if (event && event->button() == Qt::LeftButton && controller_ &&
        !controller_->isModalGizmoInteractionActive()) {
      const int frameDimension =
          controller_->beginFrameSizeBadgeInput(
              ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                  event->position()));
      if (frameDimension >= 0) {
        modalTransformNumericInput_ =
            frameDimension == 0 ? QStringLiteral("w") : QStringLiteral("h");
        updateViewportCursor(event->position());
        event->accept();
        return;
      }
    }
    if (event && event->button() == Qt::LeftButton && controller_ &&
        controller_->isModalGizmoInteractionActive()) {
      controller_->handleMouseMove(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
              event->position()));
      controller_->commitModalGizmoInteraction();
      modalTransformNumericInput_.clear();
      updateViewportCursor(event->position());
      event->accept();
      return;
    }
    if (event && event->button() == Qt::RightButton && controller_ &&
        controller_->cancelGizmoInteraction()) {
      modalTransformNumericInput_.clear();
      if (QWidget::mouseGrabber() == this) {
        releaseMouse();
      }
      clearNavigationFeedback();
      controller_->finishViewportInteraction();
      updateViewportCursor(event->position());
      event->accept();
      return;
    }
    if (activatedCallback_) {
      activatedCallback_();
    }
    // Any fresh pointer gesture takes ownership of the viewport and stops
    // residual momentum from a previous pan.
    panMomentumActive_ = false;
    panVelocityPerMs_ = {};

    if (controller_ && controller_->isPieMenuOverlayVisible()) {
      if (event->button() == Qt::LeftButton) {
        controller_->confirmPieMenuOverlaySelection();
      } else {
        controller_->cancelPieMenuOverlay();
      }
      event->accept();
      return;
    }

    if (controller_ && controller_->isViewportOverlayVisible()) {
      if (event->button() == Qt::LeftButton) {
        triggerViewportOverlayItem(event->position());
        event->accept();
        return;
      }
      if (event->button() == Qt::RightButton) {
        showViewportContextMenu(event->position());
        event->accept();
        return;
      }
      hideViewportOverlay();
    }

    qDebug() << "[VP] mousePressEvent button=" << event->button()
             << "middle=" << (event->button() == Qt::MiddleButton)
             << "space=" << spacePressed_
             << "alt=" << event->modifiers().testFlag(Qt::AltModifier)
             << "pos=" << event->position();

    if (event->button() == Qt::RightButton &&
        event->modifiers().testFlag(Qt::AltModifier)) {
      isAltZooming_ = true;
      setNavigationFeedback(NavigationFeedbackMode::Zoom);
      lastMousePos_ = event->position();
      panMomentumActive_ = false;
      panVelocityPerMs_ = {};
      lastPanSampleAt_ = std::chrono::steady_clock::now();
      grabMouse();
      if (controller_) {
        controller_->notifyViewportInteractionActivity();
      }
      setCursor(Qt::SizeVerCursor);
      event->accept();
      return;
    }

    if (beginViewportBoxZoomPress(event->position(),
                                  event->button() == Qt::LeftButton,
                                  spacePressed_, event->modifiers())) {
      if (QWidget::mouseGrabber() != this) {
        grabMouse();
      }
      event->accept();
      return;
    }

    if (event->button() == Qt::LeftButton &&
        (event->modifiers().testFlag(Qt::AltModifier) ||
         (ArtifactApplicationManager::instance() &&
          ArtifactApplicationManager::instance()->toolManager() &&
          ArtifactApplicationManager::instance()->toolManager()->activeTool() ==
              ToolType::Camera)) &&
        !event->modifiers().testFlag(Qt::ControlModifier) && controller_ &&
        !controller_->isTransformGizmoHovered(
            ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                event->position())) &&
        !maskNavigationLocked() &&
        !(ArtifactApplicationManager::instance() &&
          ArtifactApplicationManager::instance()->toolManager() &&
          ArtifactApplicationManager::instance()->toolManager()->activeTool() ==
              ToolType::Clone)) {
      isAltOrbiting_ = true;
      setNavigationFeedback(NavigationFeedbackMode::Orbit);
      orbitDragStartPos_ = event->position();
      orbitDragStartOrientation_ =
          controller_->viewportOrientationQuaternion();
      grabMouse();
      controller_->notifyViewportInteractionActivity();
      setCursor(Qt::SizeAllCursor);
      event->accept();
      return;
    }

    if (event->button() == Qt::LeftButton &&
        event->modifiers().testFlag(Qt::ControlModifier) &&
        event->modifiers().testFlag(Qt::AltModifier) && controller_) {
      controller_->placeWorkCursorAtViewportPos(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
              event->position()));
      event->accept();
      return;
    }

    if (event->button() == Qt::MiddleButton ||
        (event->button() == Qt::LeftButton && spacePressed_)) {
      isPanning_ = true;
      setNavigationFeedback(NavigationFeedbackMode::Pan);
      isPanningWithMiddle_ = (event->button() == Qt::MiddleButton);
      if (spacePressed_) {
        didSpacePan_ = true;
      }
      lastMousePos_ = event->position();
      if (controller_) {
        controller_->notifyViewportInteractionActivity();
      }
      setCursor(Qt::ClosedHandCursor);
      qDebug() << "[VP] panning started, isPanning_=" << isPanning_;

      if (didSpacePan_) {
        auto& scrubCtrl = ArtifactAudioScrubController::instance();
        scrubCtrl.setEnabled(true);
        if (auto* playback = ArtifactPlaybackService::instance()) {
          scrubCtrl.setComposition(
              static_cast<ArtifactCompositionPtr>(playback->currentComposition().lock()));
        }
        scrubCtrl.startScrub();
      }

      event->accept();
      return;
    }

    if (controller_ && !spacePressed_) {
      if (beginInteractiveRenderRegionPress(event->position(),
                                            event->button() == Qt::LeftButton,
                                            event->modifiers())) {
        if (QWidget::mouseGrabber() != this) {
          grabMouse();
        }
        event->accept();
        return;
      }
      controller_->handleMousePress(event);
      if (isSpatialGizmoDragging() || controller_->isProjectGuideDragActive() ||
          controller_->isPhysicsDragActive()) {
        if (QWidget::mouseGrabber() != this) {
          grabMouse();
        }
        updateViewportCursor(event->position());
        if (overlayWidget_) {
          overlayWidget_->update();
        }
        event->accept();
        return;
      }
    }
    QWidget::mousePressEvent(event);
  }

  void mouseMoveEvent(QMouseEvent *event) override {
    if (effectDrag_ && effectDrag_->property) {
      if (!effectDragTargetIsCurrent(*effectDrag_) ||
          effectDrag_->property->getValue() != effectDrag_->previewValue ||
          effectDrag_->property->hasKeyFrames() ||
          effectDrag_->property->hasExpression() ||
          effectDrag_->property->hasEnvelopes()) {
        finishEffectDrag(false);
      } else {
        auto &drag = *effectDrag_;
        const double currentX = event->position().x();
        const double delta = currentX - drag.lastX;
        drag.lastX = currentX;
        double sensitivity = 1.0;
        if (event->modifiers().testFlag(Qt::ShiftModifier)) {
          sensitivity *= 0.1;
        }
        if (event->modifiers().testFlag(Qt::ControlModifier)) {
          sensitivity *= 10.0;
        }
        drag.accumulatedDelta += delta * sensitivity;
        QVariant value = drag.baseline;
        if (drag.accumulatedDelta != 0.0) {
          const double draggedValue = drag.parameter.valueForDrag(
              drag.baseline.toDouble(), drag.accumulatedDelta);
          value = drag.property->getType() == ArtifactCore::PropertyType::Integer
              ? QVariant(static_cast<int>(std::round(draggedValue)))
              : QVariant(draggedValue);
        }
        if (value != drag.previewValue) {
          const auto previousPreview = drag.previewValue;
          writeEffectDragPreview(drag, value);
          drag.previewValue = drag.property->getValue();
          if (drag.previewValue != previousPreview &&
              effectDragReadoutClock_.elapsed() >= 100) {
            // Keep the live numeric readout at 10 Hz. The property and image
            // preview still update for every changed pointer value.
            updateEffectDragHandle(drag.previewValue);
            effectDragReadoutClock_.restart();
          }
        }
      }
      event->accept();
      return;
    }
    if (event && handleViewportNavigationMouseLook(event->position())) {
      updateViewportCursor(event->position());
      event->accept();
      return;
    }
    if (controller_ && controller_->isPieMenuOverlayVisible()) {
      controller_->updatePieMenuOverlayMousePos(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
              event->position()));
      event->accept();
      return;
    }
    if (controller_ && controller_->isContextMenuOverlayVisible()) {
      controller_->updateContextMenuOverlayMousePos(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
              event->position()));
      event->accept();
      return;
    }

    // Recover isPanning_ state if grabMouse() didn't work on WA_NativeWindow
    if (!isPanning_ && (event->buttons() & Qt::MiddleButton) && controller_) {
      qDebug() << "[VP] mouseMoveEvent recovering pan, buttons=" << event->buttons();
      isPanning_ = true;
      setNavigationFeedback(NavigationFeedbackMode::Pan);
      isPanningWithMiddle_ = true;
      lastMousePos_ = event->position();
    }
    if (isAltOrbiting_ && controller_) {
      const QPointF delta = event->position() - orbitDragStartPos_;
      controller_->notifyViewportInteractionActivity();
      const float yawDelta = static_cast<float>(delta.x()) * 0.55f;
      const float pitchDelta = static_cast<float>(-delta.y()) * 0.55f;
      const QQuaternion yaw =
          QQuaternion::fromAxisAndAngle(0.0f, 1.0f, 0.0f, yawDelta);
      const QVector3D localRight =
          orbitDragStartOrientation_.rotatedVector(QVector3D(1.0f, 0.0f, 0.0f));
      const QQuaternion pitch =
          QQuaternion::fromAxisAndAngle(localRight, pitchDelta);
      controller_->setViewportOrientationQuaternion(
          (pitch * yaw * orbitDragStartOrientation_).normalized());
      if (viewportOrientationChangedCallback_) {
        viewportOrientationChangedCallback_(
            controller_->viewportOrientationQuaternion());
      }
      if (overlayWidget_) {
        overlayWidget_->update();
      }
      event->accept();
      return;
    }
    if (isAltZooming_ && controller_) {
      const QPointF delta = event->position() - lastMousePos_;
      lastMousePos_ = event->position();
      controller_->notifyViewportInteractionActivity();
      const float zoomDelta = static_cast<float>(-delta.y()) * 0.01f;
      const float factor = std::exp(std::clamp(zoomDelta, -0.35f, 0.35f));
      controller_->zoomAtFactor(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
              event->position()),
          ArtifactCore::Units::ScaleFactor{factor});
      event->accept();
      return;
    }
    if (isPanning_ && controller_) {
      const QPointF delta = event->position() - lastMousePos_;
      lastMousePos_ = event->position();
      const auto now = std::chrono::steady_clock::now();
      const auto elapsedMs = std::max<int64_t>(
          1, std::chrono::duration_cast<std::chrono::milliseconds>(
                 now - lastPanSampleAt_).count());
      panVelocityPerMs_ = delta / static_cast<double>(elapsedMs);
      panVelocityPerMs_.setX(std::clamp(panVelocityPerMs_.x(), -3.0, 3.0));
      panVelocityPerMs_.setY(std::clamp(panVelocityPerMs_.y(), -3.0, 3.0));
      lastPanSampleAt_ = now;
      controller_->notifyViewportInteractionActivity();
      controller_->panBy(
          ArtifactCore::Coordinates::screenLogicalVectorFromQPointF(delta));
      qDebug() << "[VP] panning, delta=" << delta;

      if (didSpacePan_) {
        if (auto* playback = ArtifactPlaybackService::instance()) {
          ArtifactAudioScrubController::instance().updateScrubPosition(
              playback->currentFrame());
        }
      }

      event->accept();
      return;
    }

    if (controller_) {
      controller_->handleMouseMove(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
              event->position()));
      if (isSpatialGizmoDragging()) {
        // Phase 3: Use fixed-rate render tick instead of singleShot(16) + renderOneFrame().
        controller_->markRenderDirty();
        updateViewportCursor(event->position());
        event->accept();
        return;
      }
      if (spacePressed_) {
        setCursor(Qt::OpenHandCursor);
      } else {
        updateViewportCursor(event->position());
      }
    }

    QWidget::mouseMoveEvent(event);
  }

  void mouseReleaseEvent(QMouseEvent *event) override {
    if (effectDrag_ && effectDrag_->property && event->button() == Qt::LeftButton) {
      mouseMoveEvent(event);
      finishEffectDrag(true);
      event->accept();
      return;
    }
    if (viewportNavigationLooking_ && event &&
        (event->button() == Qt::LeftButton ||
         event->button() == Qt::RightButton ||
         event->button() == Qt::MiddleButton)) {
      viewportNavigationLooking_ = false;
      viewportNavigationLookSampleValid_ = false;
      if (QWidget::mouseGrabber() == this) {
        releaseMouse();
      }
      if (controller_) {
        setCursor(controller_->cursorShapeForViewportPos(
            ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                event->position())));
      } else {
        unsetCursor();
      }
      event->accept();
      return;
    }
    if (controller_ && controller_->isPieMenuOverlayVisible()) {
      if (event->button() != Qt::LeftButton) {
        controller_->cancelPieMenuOverlay();
      }
      event->accept();
      return;
    }

    if (isPanning_ &&
        ((isPanningWithMiddle_ && event->button() == Qt::MiddleButton) ||
         (!isPanningWithMiddle_ && event->button() == Qt::LeftButton))) {
      isPanning_ = false;
      isPanningWithMiddle_ = false;
      if (std::hypot(panVelocityPerMs_.x(), panVelocityPerMs_.y()) > 0.05) {
        panMomentumActive_ = true;
        auto momentumStep = std::make_shared<std::function<void()>>();
        const std::weak_ptr<std::function<void()>> weakMomentum = momentumStep;
        *momentumStep = [this, weakMomentum]() {
          if (!controller_ || !panMomentumActive_) return;
          controller_->notifyViewportInteractionActivity();
          controller_->panBy(
              ArtifactCore::Coordinates::screenLogicalVectorFromQPointF(
                  panVelocityPerMs_ * 16.0));
          panVelocityPerMs_ *= 0.86;
          if (std::hypot(panVelocityPerMs_.x(), panVelocityPerMs_.y()) < 0.015) {
            panVelocityPerMs_ = {};
            panMomentumActive_ = false;
            clearNavigationFeedback();
            controller_->finishViewportInteraction();
            return;
          }
          if (const auto next = weakMomentum.lock()) {
            QTimer::singleShot(16, this, [next]() { (*next)(); });
          }
        };
        QTimer::singleShot(16, this, [momentumStep]() { (*momentumStep)(); });
      }
      if (!panMomentumActive_) {
        clearNavigationFeedback();
      }
      if (controller_ && !panMomentumActive_) {
        controller_->finishViewportInteraction();
      }
      if (spacePressed_) {
        setCursor(Qt::OpenHandCursor);
      } else {
        unsetCursor();
      }
      if (didSpacePan_) {
        ArtifactAudioScrubController::instance().stopScrub();
      }
      event->accept();
      return;
    }

    if (isAltOrbiting_ && event->button() == Qt::LeftButton) {
      isAltOrbiting_ = false;
      clearNavigationFeedback();
      releaseMouse();
      if (controller_) {
        controller_->finishViewportInteraction();
      }
      unsetCursor();
      event->accept();
      return;
    }

    if (isAltZooming_ && event->button() == Qt::RightButton) {
      isAltZooming_ = false;
      clearNavigationFeedback();
      releaseMouse();
      if (controller_) {
        controller_->finishViewportInteraction();
      }
      unsetCursor();
      event->accept();
      return;
    }

    if (controller_) {
      const bool wasScaleDrag = isScaleDragActive();
      const bool wasSpatialGizmoDragging = isSpatialGizmoDragging();
      const bool wasPhysicsDragging = controller_->isPhysicsDragActive();
      controller_->handleMouseRelease();
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && toolManager->activeTool() == ToolType::Text) {
        auto *selection = ArtifactApplicationManager::instance()
                              ? ArtifactApplicationManager::instance()
                                    ->layerSelectionManager()
                              : nullptr;
        if (selection) {
          if (const auto layer = selection->currentLayer();
              layer && ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer)) {
            editTextLayerInline(this, layer, controller_);
          }
        }
      }
      if ((wasSpatialGizmoDragging || wasPhysicsDragging) &&
          QWidget::mouseGrabber() == this) {
        releaseMouse();
      }
      if (wasScaleDrag) {
        controller_->markRenderDirty();
      }
      if (wasScaleDrag) {
        update();
      }
      if (!wasSpatialGizmoDragging) {
        controller_->finishViewportInteraction();
      }
      if (!spacePressed_) {
        updateViewportCursor(event->position());
      }
      if (wasSpatialGizmoDragging || wasPhysicsDragging) {
        controller_->finishViewportInteraction();
        event->accept();
        return;
      }
    }

    QWidget::mouseReleaseEvent(event);
  }

  void tabletEvent(QTabletEvent *event) override {
    if (!event || !controller_) {
      QWidget::tabletEvent(event);
      return;
    }
    const float pressure = std::clamp(static_cast<float>(event->pressure()),
                                      0.0f, 1.0f);
    controller_->setPointerPressure(pressure);
    controller_->setPointerTilt(static_cast<float>(event->xTilt()),
                                 static_cast<float>(event->yTilt()));
    if (event->type() == QEvent::TabletPress) {
      panMomentumActive_ = false;
      panVelocityPerMs_ = {};
      if (activatedCallback_) {
        activatedCallback_();
      }
      controller_->notifyViewportInteractionActivity();
      QMouseEvent synth(QEvent::MouseButtonPress, event->position(),
                        event->globalPosition(), Qt::LeftButton,
                        Qt::LeftButton, event->modifiers());
      controller_->handleMousePress(&synth);
    } else if (event->type() == QEvent::TabletMove) {
      controller_->notifyViewportInteractionActivity();
      controller_->handleMouseMove(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
              event->position()));
    } else if (event->type() == QEvent::TabletRelease) {
      controller_->handleMouseRelease();
      controller_->finishViewportInteraction();
      controller_->setPointerPressure(1.0f);
      controller_->setPointerTilt(0.0f, 0.0f);
    }
    event->accept();
  }

  void leaveEvent(QEvent *event) override {
    if (!isPanning_ && !isAltOrbiting_ &&
        !isSpatialGizmoDragging()) {
      unsetCursor();
    }
    QWidget::leaveEvent(event);
  }

#ifdef Q_OS_WIN
  bool nativeEvent(const QByteArray &eventType, void *message,
                   qintptr *result) override {
    Q_UNUSED(result);
    if (eventType != "windows_generic_MSG")
      return QWidget::nativeEvent(eventType, message, result);

    auto *msg = static_cast<MSG *>(message);
    // WA_PaintOnScreen + WA_NativeWindow bypasses Qt's mouse event delivery.
    // All mouse input is therefore handled here via Win32 messages.
    // SetCapture ensures drag events arrive even when the cursor leaves the
    // client area.
    const double dpr = devicePixelRatioF();
    const QPointF physPos(GET_X_LPARAM(msg->lParam),
                          GET_Y_LPARAM(msg->lParam));
    const QPointF logPos = physPos / dpr;
    const bool altDown = (GetKeyState(VK_MENU) & 0x8000) != 0;
    const auto cancelNativePointerInteraction = [&]() {
      const bool finishControllerDrag = nativeControllerDragActive_;
      nativePointerCaptureActive_ = false;
      nativeControllerDragActive_ = false;
      isPanning_ = false;
      isPanningWithMiddle_ = false;
      isAltOrbiting_ = false;
      isAltZooming_ = false;
      clearNavigationFeedback();
      if (controller_) {
        const bool gizmoCancelled = controller_->cancelGizmoInteraction();
        if (finishControllerDrag && !gizmoCancelled) {
          controller_->handleMouseRelease();
        }
        controller_->finishViewportInteraction();
      }
      unsetCursor();
      if (GetCapture() == msg->hwnd) {
        ReleaseCapture();
      }
    };

    switch (msg->message) {
    case WM_RBUTTONDOWN:
      if (viewportNavigationActive()) {
        viewportNavigationLooking_ = true;
        viewportNavigationLookSampleValid_ = true;
        viewportNavigationLookLastPos_ = logPos;
        SetCapture(msg->hwnd);
        nativePointerCaptureActive_ = true;
        setCursor(Qt::SizeAllCursor);
        return true;
      }
      if (controller_ && controller_->cancelGizmoInteraction()) {
        nativePointerCaptureActive_ = false;
        nativeControllerDragActive_ = false;
        if (GetCapture() == msg->hwnd) {
          ReleaseCapture();
        }
        clearNavigationFeedback();
        controller_->finishViewportInteraction();
        updateViewportCursor(logPos);
        return true;
      }
      if (controller_ && controller_->isPieMenuOverlayVisible()) {
        controller_->cancelPieMenuOverlay();
        return true;
      }
      if (altDown) {
        isAltZooming_ = true;
        setNavigationFeedback(NavigationFeedbackMode::Zoom);
        lastMousePos_ = logPos;
        SetCapture(msg->hwnd);
        nativePointerCaptureActive_ = true;
        setCursor(Qt::SizeVerCursor);
        if (controller_) {
          controller_->notifyViewportInteractionActivity();
        }
        return true;
      }
      showViewportContextMenu(logPos);
      return true;

    case WM_LBUTTONDOWN: {
      if (viewportNavigationActive()) {
        viewportNavigationLooking_ = true;
        viewportNavigationLookSampleValid_ = true;
        viewportNavigationLookLastPos_ = logPos;
        SetCapture(msg->hwnd);
        nativePointerCaptureActive_ = true;
        setCursor(Qt::SizeAllCursor);
        return true;
      }
      if (controller_ && controller_->isPieMenuOverlayVisible()) {
        controller_->confirmPieMenuOverlaySelection();
        return true;
      }
      if (controller_ && controller_->isViewportOverlayVisible()) {
        triggerViewportOverlayItem(logPos);
        return true;
      }
      Qt::KeyboardModifiers pressModifiers = Qt::NoModifier;
      if (altDown) {
        pressModifiers |= Qt::AltModifier;
      }
      if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
        pressModifiers |= Qt::ControlModifier;
      }
      if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
        pressModifiers |= Qt::ShiftModifier;
      }
      if (beginViewportBoxZoomPress(logPos, true, spacePressed_,
                                    pressModifiers)) {
        SetCapture(msg->hwnd);
        nativePointerCaptureActive_ = true;
        // Treated as a controller-owned drag so WM_CANCELMODE/KILLFOCUS ends
        // the marquee through the same release path as a normal button-up.
        nativeControllerDragActive_ = true;
        updateViewportCursor(logPos);
        if (overlayWidget_)
          overlayWidget_->update();
        return true;
      }
      if (spacePressed_) {
        isPanning_ = true;
        setNavigationFeedback(NavigationFeedbackMode::Pan);
        isPanningWithMiddle_ = false;
        lastMousePos_ = logPos;
        SetCapture(msg->hwnd);
        nativePointerCaptureActive_ = true;
        setCursor(Qt::ClosedHandCursor);
        if (controller_)
          controller_->notifyViewportInteractionActivity();
      } else if ((altDown ||
                  (ArtifactApplicationManager::instance() &&
                   ArtifactApplicationManager::instance()->toolManager() &&
                   ArtifactApplicationManager::instance()->toolManager()->activeTool() ==
                       ToolType::Camera)) &&
                 (GetKeyState(VK_CONTROL) & 0x8000) == 0 &&
                 controller_ &&
                 !controller_->isTransformGizmoHovered(
                     ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                         logPos)) &&
                 !maskNavigationLocked()) {
        isAltOrbiting_ = true;
        setNavigationFeedback(NavigationFeedbackMode::Orbit);
        orbitDragStartPos_ = logPos;
        orbitDragStartOrientation_ =
            controller_->viewportOrientationQuaternion();
        SetCapture(msg->hwnd);
        nativePointerCaptureActive_ = true;
        setCursor(Qt::SizeAllCursor);
        controller_->notifyViewportInteractionActivity();
      } else if (altDown && (GetKeyState(VK_CONTROL) & 0x8000) != 0 &&
                 controller_) {
        controller_->placeWorkCursorAtViewportPos(
            ArtifactCore::Coordinates::screenLogicalPointFromQPointF(logPos));
      } else if (controller_ &&
                 beginInteractiveRenderRegionPress(logPos, true,
                                                   pressModifiers)) {
        SetCapture(msg->hwnd);
        nativePointerCaptureActive_ = true;
        nativeControllerDragActive_ = true;
        updateViewportCursor(logPos);
        if (overlayWidget_)
          overlayWidget_->update();
      } else if (controller_) {
        QMouseEvent synth(QEvent::MouseButtonPress, logPos,
                          mapToGlobal(logPos), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        controller_->handleMousePress(&synth);
        if (isSpatialGizmoDragging() || controller_->isProjectGuideDragActive()) {
          SetCapture(msg->hwnd);
          nativePointerCaptureActive_ = true;
          nativeControllerDragActive_ = true;
          updateViewportCursor(logPos);
          if (overlayWidget_)
            overlayWidget_->update();
        }
      }
      return true;
    }
    case WM_LBUTTONDBLCLK: {
      Qt::KeyboardModifiers modifiers = Qt::NoModifier;
      if (altDown) {
        modifiers |= Qt::AltModifier;
      }
      if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
        modifiers |= Qt::ControlModifier;
      }
      if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
        modifiers |= Qt::ShiftModifier;
      }
      handleViewportDoubleClick(logPos, modifiers);
      return true;
    }

    case WM_LBUTTONUP:
      if (viewportNavigationLooking_) {
        viewportNavigationLooking_ = false;
        viewportNavigationLookSampleValid_ = false;
        nativePointerCaptureActive_ = false;
        if (GetCapture() == msg->hwnd) {
          ReleaseCapture();
        }
        unsetCursor();
        return true;
      }
      if (isAltOrbiting_) {
        isAltOrbiting_ = false;
        clearNavigationFeedback();
        if (controller_)
          controller_->finishViewportInteraction();
        unsetCursor();
      } else if (isPanning_ && !isPanningWithMiddle_) {
        isPanning_ = false;
        clearNavigationFeedback();
        if (controller_)
          controller_->finishViewportInteraction();
        if (!spacePressed_)
          unsetCursor();
      } else if (controller_) {
        controller_->handleMouseRelease();
        if (overlayWidget_)
          overlayWidget_->update();
        controller_->markRenderDirty();
        controller_->finishViewportInteraction();
      }
      nativeControllerDragActive_ = false;
      nativePointerCaptureActive_ = false;
      if (GetCapture() == msg->hwnd) {
        ReleaseCapture();
      }
      return true;

    case WM_MBUTTONDOWN:
      if (viewportNavigationActive()) {
        viewportNavigationLooking_ = true;
        viewportNavigationLookSampleValid_ = true;
        viewportNavigationLookLastPos_ = logPos;
        SetCapture(msg->hwnd);
        nativePointerCaptureActive_ = true;
        setCursor(Qt::SizeAllCursor);
        return true;
      }
      isPanning_ = true;
      setNavigationFeedback(NavigationFeedbackMode::Pan);
      isPanningWithMiddle_ = true;
      lastMousePos_ = logPos;
      SetCapture(msg->hwnd);
      nativePointerCaptureActive_ = true;
      setCursor(Qt::ClosedHandCursor);
      if (controller_)
        controller_->notifyViewportInteractionActivity();
      return true;

    case WM_MBUTTONUP:
      if (viewportNavigationLooking_) {
        viewportNavigationLooking_ = false;
        viewportNavigationLookSampleValid_ = false;
        nativePointerCaptureActive_ = false;
        if (GetCapture() == msg->hwnd) {
          ReleaseCapture();
        }
        updateViewportCursor(logPos);
        return true;
      }
      if (isPanning_ && isPanningWithMiddle_) {
        isPanning_ = false;
        isPanningWithMiddle_ = false;
        clearNavigationFeedback();
        nativePointerCaptureActive_ = false;
        if (GetCapture() == msg->hwnd)
          ReleaseCapture();
        if (controller_)
          controller_->finishViewportInteraction();
        if (!spacePressed_)
          unsetCursor();
      }
      return true;

    case WM_RBUTTONUP:
      if (viewportNavigationLooking_) {
        viewportNavigationLooking_ = false;
        viewportNavigationLookSampleValid_ = false;
        nativePointerCaptureActive_ = false;
        if (GetCapture() == msg->hwnd) {
          ReleaseCapture();
        }
        updateViewportCursor(logPos);
        return true;
      }
      if (isAltZooming_) {
        isAltZooming_ = false;
        clearNavigationFeedback();
        nativePointerCaptureActive_ = false;
        if (GetCapture() == msg->hwnd)
          ReleaseCapture();
        if (controller_) {
          controller_->finishViewportInteraction();
        }
        unsetCursor();
        return true;
      }
      break;

    case WM_MOUSEMOVE:
      if (handleViewportNavigationMouseLook(logPos)) {
        updateViewportCursor(logPos);
        return true;
      }
      if (controller_ && controller_->isPieMenuOverlayVisible()) {
        controller_->updatePieMenuOverlayMousePos(
            ArtifactCore::Coordinates::screenLogicalPointFromQPointF(logPos));
        return true;
      }
      if (isAltOrbiting_ && controller_) {
        const QPointF delta = logPos - orbitDragStartPos_;
        controller_->notifyViewportInteractionActivity();
        const float yawDelta = static_cast<float>(delta.x()) * 0.55f;
        const float pitchDelta = static_cast<float>(-delta.y()) * 0.55f;
        const QQuaternion yaw =
            QQuaternion::fromAxisAndAngle(0.0f, 1.0f, 0.0f, yawDelta);
        const QVector3D localRight =
            orbitDragStartOrientation_.rotatedVector(
                QVector3D(1.0f, 0.0f, 0.0f));
        const QQuaternion pitch =
            QQuaternion::fromAxisAndAngle(localRight, pitchDelta);
        controller_->setViewportOrientationQuaternion(
            (pitch * yaw * orbitDragStartOrientation_).normalized());
        if (viewportOrientationChangedCallback_) {
          viewportOrientationChangedCallback_(
              controller_->viewportOrientationQuaternion());
        }
        if (overlayWidget_)
          overlayWidget_->update();
        return true;
      }
      if (isAltZooming_ && controller_) {
        const QPointF delta = logPos - lastMousePos_;
        lastMousePos_ = logPos;
        controller_->notifyViewportInteractionActivity();
        const float zoomDelta = static_cast<float>(-delta.y()) * 0.01f;
        const float factor = std::exp(std::clamp(zoomDelta, -0.35f, 0.35f));
        controller_->zoomAtFactor(
            ArtifactCore::Coordinates::screenLogicalPointFromQPointF(logPos),
            ArtifactCore::Units::ScaleFactor{factor});
        return true;
      }
      if (isPanning_ && controller_) {
        const QPointF delta = logPos - lastMousePos_;
        lastMousePos_ = logPos;
        controller_->notifyViewportInteractionActivity();
        controller_->panBy(
            ArtifactCore::Coordinates::screenLogicalVectorFromQPointF(delta));
        return true;
      }
      if (((msg->wParam & MK_LBUTTON) || isSpatialGizmoDragging()) &&
          controller_) {
        if ((msg->wParam & MK_LBUTTON) && GetCapture() != msg->hwnd) {
          SetCapture(msg->hwnd);
          nativePointerCaptureActive_ = true;
          nativeControllerDragActive_ = true;
        }
        controller_->handleMouseMove(
            ArtifactCore::Coordinates::screenLogicalPointFromQPointF(logPos));
        if (isSpatialGizmoDragging()) {
          // Phase 3: Use fixed-rate render tick instead of singleShot(16) + renderOneFrame().
          controller_->markRenderDirty();
          updateViewportCursor(logPos);
          return true;
        }
        updateViewportCursor(logPos);
      }
      break;

    case WM_CANCELMODE:
    case WM_KILLFOCUS:
      if (nativePointerCaptureActive_ || nativeControllerDragActive_) {
        cancelNativePointerInteraction();
        return true;
      }
      break;

    case WM_CAPTURECHANGED:
      if ((nativePointerCaptureActive_ || nativeControllerDragActive_) &&
          reinterpret_cast<HWND>(msg->lParam) != msg->hwnd) {
        cancelNativePointerInteraction();
      }
      break;

    default:
      break;
    }
    return QWidget::nativeEvent(eventType, message, result);
  }
#endif

  void keyPressEvent(QKeyEvent *event) override {
    if (viewportNavigationActive() && handleViewportNavigationKeyPress(event)) {
      return;
    }
    if (effectDrag_ && event->key() == Qt::Key_Escape) {
      finishEffectDrag(false);
      event->accept();
      return;
    }
    if (event && event->key() == Qt::Key_Escape && !event->isAutoRepeat()) {
      const bool hadPanInteraction =
          isPanning_ || panMomentumActive_ ||
          std::hypot(panVelocityPerMs_.x(), panVelocityPerMs_.y()) > 0.0;
      panMomentumActive_ = false;
      panVelocityPerMs_ = {};
      if (hadPanInteraction) {
        isPanning_ = false;
        isPanningWithMiddle_ = false;
        clearNavigationFeedback();
        if (controller_) {
          controller_->finishViewportInteraction();
        }
      }
    }
    if (auto *owner = qobject_cast<ArtifactCompositionEditor *>(parentWidget())) {
      if (owner->handleImportPlacementKeyPress(event)) {
        return;
      }
    }
    // P0-1 Box zoom cancel via Escape while the marquee is active.
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        controller_ && controller_->isBoxZoomInteractionActive()) {
      controller_->cancelBoxZoomInteraction();
      event->accept();
      return;
    }
    // Project guide drag cancel via Escape restores the pre-drag set.
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        controller_ && controller_->isProjectGuideDragActive()) {
      controller_->cancelProjectGuideDrag();
      event->accept();
      return;
    }
    // P0-2 Tumble pivot clear via Escape while the override is active.
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        controller_ && controller_->isTumblePivotOverrideEnabled()) {
      controller_->clearTumblePivot();
      event->accept();
      return;
    }
    // P0-3a Interactive Render Region Escape cancel while active.
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        controller_ && controller_->isInteractiveRenderRegionActive()) {
      controller_->clearInteractiveRenderRegion();
      event->accept();
      return;
    }
    // P0-3a IRR toggle via ShortcutBindings. A real press+drag flow is
    // also wired through mousePressEvent for marquee definition; this is
    // the palette-style on/off entry.
    if (!event->isAutoRepeat() && controller_ &&
        ArtifactCore::ShortcutBindings::instance().matchesInContext(event, ArtifactCore::ShortcutId::ViewInteractiveRenderRegion, QStringLiteral("Viewport.Composition"))) {
      if (controller_->isInteractiveRenderRegionActive()) {
        controller_->clearInteractiveRenderRegion();
      } else {
        // Begin with a default 60% canvas rect centered on the viewport.
        const QPointF pointer = mapFromGlobal(QCursor::pos());
        const float viewportW =
            std::max(1.0f, static_cast<float>(width()));
        const float viewportH =
            std::max(1.0f, static_cast<float>(height()));
        if (controller_->renderer()) {
          const float zoom =
              std::max(0.001f, controller_->renderer()->getZoom());
          float panX = 0.0f;
          float panY = 0.0f;
          controller_->renderer()->getPan(panX, panY);
          const QRectF canvasRect(
              (pointer.x() - viewportW * 0.3f - panX) / zoom,
              (pointer.y() - viewportH * 0.3f - panY) / zoom,
              (viewportW * 0.6f) / zoom,
              (viewportH * 0.6f) / zoom);
          controller_->setInteractiveRenderRegion(
              {{canvasRect.left(), canvasRect.top()},
               {canvasRect.right(), canvasRect.bottom()}});
        }
      }
      event->accept();
      return;
    }
    // P0-2 Tumble pivot set on Space+Z while the cursor is over the
    // viewport. ShortcutBindings is the canonical owner of the binding.
    if (!event->isAutoRepeat() && controller_ &&
        ArtifactCore::ShortcutBindings::instance().matchesInContext(event, ArtifactCore::ShortcutId::ViewTumblePivotUnderCursor, QStringLiteral("Viewport.Composition"))) {
      const QPointF pointer = mapFromGlobal(QCursor::pos());
      controller_->setTumblePivotAtViewportPos(
          ArtifactCore::Coordinates::screenLogicalPointFromQPointF(pointer));
      event->accept();
      return;
    }
    // Blender-style transform semantics: Esc restores the drag-start
    // transform instead of committing the in-progress frame gizmo edit.
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        controller_) {
      controller_->clearMotionPathSelection();
    }
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        controller_ && controller_->cancelGizmoInteraction()) {
      modalTransformNumericInput_.clear();
      nativePointerCaptureActive_ = false;
      nativeControllerDragActive_ = false;
      if (QWidget::mouseGrabber() == this) {
        releaseMouse();
      }
#ifdef Q_OS_WIN
      if (GetCapture() == reinterpret_cast<HWND>(winId())) {
        ReleaseCapture();
      }
#endif
      clearNavigationFeedback();
      controller_->finishViewportInteraction();
      updateViewportCursor(mapFromGlobal(QCursor::pos()));
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && controller_ &&
        controller_->isModalGizmoInteractionActive()) {
      const auto applyModalNumericInput = [&]() {
        QString numericToken = modalTransformNumericInput_;
        int frameDimension = -1;
        if (numericToken.startsWith(QLatin1Char('w'), Qt::CaseInsensitive)) {
          frameDimension = 0;
          numericToken.remove(0, 1);
        } else if (numericToken.startsWith(QLatin1Char('h'),
                                           Qt::CaseInsensitive)) {
          frameDimension = 1;
          numericToken.remove(0, 1);
        }
        bool numericOk = false;
        const float numericValue = numericToken.toFloat(&numericOk);
        if (!numericOk) return false;
        const auto pointer =
            ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                mapFromGlobal(QCursor::pos()));
        if (frameDimension >= 0) {
          return controller_->setModalGizmoFrameDimension(
              frameDimension, ArtifactCore::Units::Pixels{numericValue},
              pointer);
        }
        switch (controller_->gizmoMode()) {
        case TransformGizmo::Mode::Move:
          return controller_->setModalGizmoNumericInput(
              ArtifactCore::Units::WorldLength{numericValue}, pointer);
        case TransformGizmo::Mode::Rotate:
          return controller_->setModalGizmoNumericInput(
              ArtifactCore::Units::Degrees{numericValue}, pointer);
        case TransformGizmo::Mode::Scale:
          return controller_->setModalGizmoNumericInput(
              ArtifactCore::Units::ScaleFactor{numericValue}, pointer);
        default:
          return false;
        }
      };
      if ((event->key() == Qt::Key_Return ||
           event->key() == Qt::Key_Enter) &&
          event->modifiers() == Qt::NoModifier) {
        controller_->commitModalGizmoInteraction();
        modalTransformNumericInput_.clear();
        updateViewportCursor(mapFromGlobal(QCursor::pos()));
        event->accept();
        return;
      }
      int constraintAxis = -1;
      if (event->modifiers() == Qt::NoModifier &&
          controller_->gizmoMode() == TransformGizmo::Mode::Scale &&
          modalTransformNumericInput_.isEmpty() &&
          (event->key() == Qt::Key_W || event->key() == Qt::Key_H)) {
        modalTransformNumericInput_ =
            event->key() == Qt::Key_W ? QStringLiteral("w")
                                      : QStringLiteral("h");
        event->accept();
        return;
      }
      if (event->key() == Qt::Key_X) constraintAxis = 0;
      if (event->key() == Qt::Key_Y) constraintAxis = 1;
      if (event->key() == Qt::Key_Z) constraintAxis = 2;
      if (constraintAxis >= 0 && event->modifiers() == Qt::NoModifier &&
          controller_->constrainModalGizmoInteraction(
              constraintAxis,
              ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                  mapFromGlobal(QCursor::pos())))) {
        if (!modalTransformNumericInput_.isEmpty() &&
            modalTransformNumericInput_ != QStringLiteral("-")) {
          applyModalNumericInput();
        }
        event->accept();
        return;
      }
      if (event->key() == Qt::Key_Backspace &&
          event->modifiers() == Qt::NoModifier) {
        if (!modalTransformNumericInput_.isEmpty()) {
          modalTransformNumericInput_.chop(1);
        }
        if (modalTransformNumericInput_.isEmpty() ||
            modalTransformNumericInput_ == QStringLiteral("-") ||
            modalTransformNumericInput_.compare(QStringLiteral("w"),
                                                Qt::CaseInsensitive) == 0 ||
            modalTransformNumericInput_.compare(QStringLiteral("h"),
                                                Qt::CaseInsensitive) == 0) {
          controller_->clearModalGizmoNumericInput();
          controller_->handleMouseMove(
              ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                  mapFromGlobal(QCursor::pos())));
        } else {
          applyModalNumericInput();
        }
        event->accept();
        return;
      }
      const QString typed = event->text();
      const bool plainNumericModifier =
          event->modifiers() == Qt::NoModifier ||
          event->modifiers() == Qt::KeypadModifier;
      if (plainNumericModifier && typed.size() == 1) {
        const QChar character = typed.front();
        bool acceptedNumericCharacter = character.isDigit();
        if ((character == QLatin1Char('.') || character == QLatin1Char(',')) &&
            !modalTransformNumericInput_.contains(QLatin1Char('.'))) {
          if (modalTransformNumericInput_.isEmpty() ||
              modalTransformNumericInput_ == QStringLiteral("-") ||
              modalTransformNumericInput_.compare(QStringLiteral("w"),
                                                  Qt::CaseInsensitive) == 0 ||
              modalTransformNumericInput_.compare(QStringLiteral("h"),
                                                  Qt::CaseInsensitive) == 0) {
            modalTransformNumericInput_ += QLatin1Char('0');
          }
          modalTransformNumericInput_ += QLatin1Char('.');
          acceptedNumericCharacter = true;
        } else if (character == QLatin1Char('-') &&
                   !modalTransformNumericInput_.startsWith(
                       QLatin1Char('w'), Qt::CaseInsensitive) &&
                   !modalTransformNumericInput_.startsWith(
                       QLatin1Char('h'), Qt::CaseInsensitive)) {
          if (modalTransformNumericInput_.startsWith(QLatin1Char('-'))) {
            modalTransformNumericInput_.remove(0, 1);
          } else {
            modalTransformNumericInput_.prepend(QLatin1Char('-'));
          }
          acceptedNumericCharacter = true;
        } else if (character.isDigit()) {
          modalTransformNumericInput_ += character;
        }
        if (acceptedNumericCharacter) {
          applyModalNumericInput();
          event->accept();
          return;
        }
      }
      if (event->modifiers() == Qt::NoModifier &&
          (event->key() == Qt::Key_G || event->key() == Qt::Key_R ||
           event->key() == Qt::Key_S)) {
        // Switching modal operation starts again from the pre-transform
        // snapshot, matching Blender's non-destructive mode switch behavior.
        controller_->cancelGizmoInteraction();
        modalTransformNumericInput_.clear();
      }
    }
    if (!event->isAutoRepeat() &&
        (event->key() == Qt::Key_Return ||
         event->key() == Qt::Key_Enter) &&
        event->modifiers() == Qt::NoModifier && controller_ &&
        controller_->hasPendingShapePathCreation() &&
        controller_->finalizePendingShapePathCreation()) {
      clearNavigationFeedback();
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        controller_ && controller_->hasPendingShapePathCreation()) {
      controller_->cancelPendingShapePathCreation();
      clearNavigationFeedback();
      controller_->finishViewportInteraction();
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        controller_ && controller_->hasPendingMaskEdit()) {
      controller_->cancelMaskInteraction();
      clearNavigationFeedback();
      controller_->finishViewportInteraction();
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        controller_ && controller_->cancelTextToolInteraction()) {
      clearNavigationFeedback();
      controller_->finishViewportInteraction();
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        controller_ && controller_->clearRigSelection()) {
      event->accept();
      return;
    }
    // F4: Escape clears the main-VP shape vertex selection.
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        controller_ && controller_->clearShapePathSelection()) {
      clearNavigationFeedback();
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_Tab &&
        event->modifiers().testFlag(Qt::ControlModifier)) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr) {
        const bool rigMode = toolManager->activeTool() == ToolType::RigSelect ||
            toolManager->activeTool() == ToolType::RigWeight;
        toolManager->setActiveTool(rigMode ? ToolType::Selection
                                           : ToolType::RigSelect);
        if (controller_) {
          if (rigMode) controller_->clearRigSelection();
          controller_->setInfoOverlayText(
              QStringLiteral("Rig Mode"),
              rigMode ? QStringLiteral("Rig editing exited")
                      : QStringLiteral("Rig Select active"));
        }
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() &&
        (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) &&
        controller_ &&
        ArtifactApplicationManager::instance() &&
        ArtifactApplicationManager::instance()->toolManager() &&
        ArtifactApplicationManager::instance()->toolManager()->activeTool() ==
            ToolType::Puppet && controller_->deleteSelectedPuppetPin()) {
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && controller_ &&
        ArtifactApplicationManager::instance() &&
        ArtifactApplicationManager::instance()->toolManager() &&
        ArtifactApplicationManager::instance()->toolManager()->activeTool() ==
            ToolType::Puppet) {
      auto *puppet = ArtifactApplicationManager::instance()->puppetTool();
      if (puppet && (event->key() == Qt::Key_O || event->key() == Qt::Key_BracketLeft ||
                     event->key() == Qt::Key_BracketRight)) {
        if (event->key() == Qt::Key_O) {
          puppet->setProportionalEditingEnabled(
              !puppet->isProportionalEditingEnabled());
        } else {
          const float direction = event->key() == Qt::Key_BracketRight ? 1.25f : 0.8f;
          puppet->setProportionalEditRadius(puppet->proportionalEditRadius() * direction);
        }
        if (controller_) {
          controller_->setInfoOverlayText(
              QStringLiteral("Puppet Proportional Editing"),
              puppet->isProportionalEditingEnabled()
                  ? QStringLiteral("On · radius %1").arg(puppet->proportionalEditRadius(), 0, 'f', 1)
                  : QStringLiteral("Off"));
        }
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() && controller_ &&
        ArtifactApplicationManager::instance() &&
        ArtifactApplicationManager::instance()->toolManager() &&
        ArtifactApplicationManager::instance()->toolManager()->activeTool() ==
            ToolType::Pen &&
        (event->key() == Qt::Key_O || event->key() == Qt::Key_BracketLeft ||
         event->key() == Qt::Key_BracketRight)) {
      if (event->key() == Qt::Key_O) {
        controller_->setMaskProportionalEditingEnabled(
            !controller_->isMaskProportionalEditingEnabled());
      } else {
        const float direction = event->key() == Qt::Key_BracketRight ? 1.25f : 0.8f;
        controller_->setMaskProportionalEditRadius(
            controller_->maskProportionalEditRadius() * direction);
      }
      controller_->setInfoOverlayText(
          QStringLiteral("Mask Proportional Editing"),
          controller_->isMaskProportionalEditingEnabled()
              ? QStringLiteral("On · radius %1").arg(
                    controller_->maskProportionalEditRadius(), 0, 'f', 1)
              : QStringLiteral("Off"));
      event->accept();
      return;
    }
      if (!event->isAutoRepeat() && event->key() == Qt::Key_Backspace &&
          event->modifiers() == Qt::NoModifier && controller_) {
        auto *toolManager = ArtifactApplicationManager::instance()
                                ? ArtifactApplicationManager::instance()->toolManager()
                                : nullptr;
        if (toolManager && toolManager->activeTool() == ToolType::Pen &&
            controller_->removeLastPendingShapePathVertex()) {
        event->accept();
        return;
      }
      if (toolManager && toolManager->activeTool() == ToolType::Pen &&
          controller_->removeLastPendingMaskVertex()) {
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() &&
        (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) &&
        controller_ && (controller_->deleteSelectedShapePathVertices() ||
                        controller_->deleteSelectedMaskVertices() ||
                        controller_->deleteHoveredMaskVertex())) {
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_A &&
        event->modifiers().testFlag(Qt::ControlModifier) && controller_) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && toolManager->activeTool() == ToolType::Pen) {
        controller_->selectAllMaskVertices();
        event->accept();
        return;
      }
      // F4: Ctrl+A selects all shape vertices in the main VP.
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && (toolManager->activeTool() == ToolType::Selection ||
                          toolManager->activeTool() == ToolType::Shape)) {
        controller_->selectAllShapePathVertices();
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_D &&
        event->modifiers().testFlag(Qt::ControlModifier) && controller_ &&
        controller_->duplicateHoveredMask()) {
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_Z &&
        event->modifiers() == (Qt::ControlModifier | Qt::AltModifier)) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && toolManager->activeTool() == ToolType::Eraser) {
        const auto comp = currentComposition();
        const auto layer = comp && controller_
            ? comp->layerById(controller_->selectedLayerId())
            : ArtifactAbstractLayerPtr{};
        if (const auto paintLayer = layer
                                        ? ArtifactCore::dynamicPointerCast<ArtifactPaintLayer>(layer)
                                        : ArtifactCore::SharedPtr<ArtifactPaintLayer>{}) {
          if (paintLayer->canUndo()) {
            paintLayer->undoLastStroke();
            if (comp) {
              ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
                  LayerChangedEvent{comp->id().toString(), paintLayer->id().toString(),
                                    LayerChangedEvent::ChangeType::Modified});
            }
            if (controller_) {
              controller_->setInfoOverlayText(
                  QStringLiteral("Eraser"),
                  QStringLiteral("Last paint stroke removed"));
              controller_->markRenderDirty();
            }
            event->accept();
            return;
          }
        }
      }
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_C &&
        event->modifiers().testFlag(Qt::ControlModifier) && controller_ &&
        controller_->copyHoveredMask()) {
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_V &&
        event->modifiers().testFlag(Qt::ControlModifier) && controller_ &&
        controller_->pasteMask()) {
      event->accept();
      return;
    }
    auto *toolManager = ArtifactApplicationManager::instance()
                            ? ArtifactApplicationManager::instance()->toolManager()
                            : nullptr;
    // Blender-compatible duplicate-and-move. This lives in the focused
    // viewport so it does not shadow Ctrl+D (the application's ordinary
    // duplicate command) in other panels.
    if (!event->isAutoRepeat() && event->key() == Qt::Key_D &&
        event->modifiers() == Qt::ShiftModifier && controller_) {
      const auto comp = currentComposition();
      QVector<LayerID> sourceIds;
      if (auto *selection = ArtifactApplicationManager::instance()
                                ? ArtifactApplicationManager::instance()
                                      ->layerSelectionManager()
                                : nullptr) {
        for (const auto &layer : selection->selectedLayers()) {
          if (layer && !layer->isLocked() && !layer->isSelectionLocked()) {
            sourceIds.push_back(layer->id());
          }
        }
      }
      if (sourceIds.isEmpty() && !controller_->selectedLayerId().isNil()) {
        sourceIds.push_back(controller_->selectedLayerId());
      }
      if (comp && !sourceIds.isEmpty()) {
        QSet<LayerID> beforeIds;
        for (const auto &layer : comp->allLayer()) {
          if (layer) beforeIds.insert(layer->id());
        }
        if (auto *service = ArtifactProjectService::instance(); service) {
          bool duplicatedAny = false;
          for (const LayerID &sourceId : sourceIds) {
            duplicatedAny =
                service->duplicateLayerInCurrentComposition(sourceId) ||
                duplicatedAny;
          }
          QVector<ArtifactAbstractLayerPtr> duplicates;
          for (const auto &layer : comp->allLayer()) {
            if (layer && !beforeIds.contains(layer->id())) {
              duplicates.push_back(layer);
            }
          }
          if (duplicatedAny && !duplicates.isEmpty()) {
            if (auto *selection = ArtifactApplicationManager::instance()
                                      ? ArtifactApplicationManager::instance()
                                            ->layerSelectionManager()
                                      : nullptr) {
              selection->clearSelection();
              for (const auto &duplicate : duplicates) {
                selection->addToSelection(duplicate);
              }
            }
            controller_->setSelectedLayerId(duplicates.front()->id());
            if (toolManager) toolManager->setActiveTool(ToolType::Move);
            QPointF modalStartQPointF = mapFromGlobal(QCursor::pos());
            if (!rect().contains(modalStartQPointF.toPoint())) {
              modalStartQPointF =
                  QPointF(rect().center()) + QPointF(80.0, 0.0);
            }
            controller_->beginModalGizmoInteraction(
                TransformGizmo::Mode::Move,
                ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                    modalStartQPointF));
            modalTransformNumericInput_.clear();
            controller_->setInfoOverlayText(
                QStringLiteral("Duplicate"),
                QStringLiteral("Duplicate created — move, then Enter to confirm"));
            event->accept();
            return;
          }
        }
      }
    }
    // Preserve Blender's clear-transform grammar without claiming the plain
    // G/R/S keys from the active transform modal.
    if (!event->isAutoRepeat() && controller_ &&
        event->modifiers() == Qt::AltModifier &&
        (event->key() == Qt::Key_G || event->key() == Qt::Key_R ||
         event->key() == Qt::Key_S)) {
      const int component = event->key() == Qt::Key_G
          ? 0 : event->key() == Qt::Key_R ? 1 : 2;
      if (controller_->resetSelectedTransformComponent(component)) {
        controller_->setInfoOverlayText(
            QStringLiteral("Clear Transform"),
            component == 0 ? QStringLiteral("Location reset")
                           : component == 1 ? QStringLiteral("Rotation reset")
                                            : QStringLiteral("Scale reset"));
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() && controller_ &&
        (event->modifiers() == Qt::ShiftModifier ||
         event->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)) &&
        (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right ||
         event->key() == Qt::Key_Up || event->key() == Qt::Key_Down)) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && toolManager->activeTool() == ToolType::RigSelect) {
        const float step = event->modifiers().testFlag(Qt::ControlModifier)
            ? 10.0f : 1.0f;
        QVector2D delta;
        if (event->key() == Qt::Key_Left) delta = QVector2D(-step, 0.0f);
        if (event->key() == Qt::Key_Right) delta = QVector2D(step, 0.0f);
        if (event->key() == Qt::Key_Up) delta = QVector2D(0.0f, -step);
        if (event->key() == Qt::Key_Down) delta = QVector2D(0.0f, step);
        if (controller_->nudgeSelectedRigControl(delta)) {
          event->accept();
          return;
        }
      }
    }
    if (!event->isAutoRepeat() && controller_ &&
        event->key() == Qt::Key_Up && controller_->moveHoveredMask(-1)) {
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && controller_ &&
        event->key() == Qt::Key_Down && controller_->moveHoveredMask(1)) {
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_N && controller_) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && toolManager->activeTool() == ToolType::RigWeight) {
        if (controller_->normalizeRigWeights()) {
          controller_->setInfoOverlayText(
              QStringLiteral("Rig Weights"),
              QStringLiteral("Normalized all vertex weights"));
        }
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() && controller_ &&
        event->key() == Qt::Key_E &&
        event->modifiers() == Qt::NoModifier) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && toolManager->activeTool() == ToolType::RigSelect &&
          controller_->nudgeSelectedRigBoneRotation(
              ArtifactCore::Units::Degrees{15.0f})) {
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() && controller_ &&
        event->key() == Qt::Key_E &&
        event->modifiers() == Qt::ShiftModifier) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && toolManager->activeTool() == ToolType::RigSelect &&
          controller_->nudgeSelectedRigBoneRotation(
              ArtifactCore::Units::Degrees{-15.0f})) {
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_S && controller_) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && toolManager->activeTool() == ToolType::RigWeight) {
        if (controller_->smoothRigWeights()) {
          controller_->setInfoOverlayText(
              QStringLiteral("Rig Weights"),
              QStringLiteral("Smoothed selected bone weights"));
        }
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_M && controller_) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && toolManager->activeTool() == ToolType::RigWeight) {
        if (controller_->mirrorRigWeights()) {
          controller_->setInfoOverlayText(
              QStringLiteral("Rig Weights"),
              QStringLiteral("Mirrored selected bone weights"));
        }
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() && controller_ &&
        event->modifiers().testFlag(Qt::ControlModifier) &&
        event->modifiers().testFlag(Qt::ShiftModifier) &&
        (event->key() == Qt::Key_C || event->key() == Qt::Key_V ||
         event->key() == Qt::Key_B)) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && (toolManager->activeTool() == ToolType::RigSelect ||
                          toolManager->activeTool() == ToolType::RigWeight)) {
        const bool handled = event->key() == Qt::Key_C
            ? controller_->captureRigPose()
            : controller_->applyCapturedRigPose(
                  event->key() == Qt::Key_B ? 0.5f : 1.0f);
        if (handled) {
          controller_->setInfoOverlayText(
              QStringLiteral("Rig Pose"),
              event->key() == Qt::Key_C
                  ? QStringLiteral("Pose captured")
                  : event->key() == Qt::Key_B
                      ? QStringLiteral("Pose blended 50%")
                      : QStringLiteral("Pose applied"));
        }
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() && controller_ &&
        event->key() == Qt::Key_Backspace &&
        event->modifiers().testFlag(Qt::ControlModifier) &&
        event->modifiers().testFlag(Qt::ShiftModifier) &&
        event->modifiers().testFlag(Qt::AltModifier)) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && (toolManager->activeTool() == ToolType::RigSelect ||
                          toolManager->activeTool() == ToolType::RigWeight)) {
        controller_->clearRigPoseSlots();
        controller_->setInfoOverlayText(
            QStringLiteral("Rig Pose"), QStringLiteral("All pose slots cleared"));
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() && controller_ &&
        event->modifiers().testFlag(Qt::ControlModifier) &&
        event->modifiers().testFlag(Qt::ShiftModifier) &&
        (event->key() >= Qt::Key_1 && event->key() <= Qt::Key_9)) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && (toolManager->activeTool() == ToolType::RigSelect ||
                          toolManager->activeTool() == ToolType::RigWeight)) {
        const int slot = static_cast<int>(event->key() - Qt::Key_0);
        const bool load = event->modifiers().testFlag(Qt::AltModifier);
        const bool handled = load
            ? controller_->applyRigPoseSlot(slot)
            : controller_->saveRigPoseSlot(slot);
        if (handled) {
          controller_->setInfoOverlayText(
              QStringLiteral("Rig Pose Slot %1").arg(slot),
              load ? QStringLiteral("Pose loaded")
                   : QStringLiteral("Pose saved"));
        }
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() && controller_ &&
        (event->key() == Qt::Key_BracketLeft ||
         event->key() == Qt::Key_BracketRight)) {
      if (toolManager && toolManager->activeTool() == ToolType::Pen) {
        const ArtifactCore::Units::OpacityDelta delta{
            event->key() == Qt::Key_BracketRight ? 0.1f : -0.1f};
        if (controller_->adjustHoveredMaskOpacity(
                delta)) {
          event->accept();
          return;
        }
      }
      if (toolManager &&
          (toolManager->activeTool() == ToolType::Brush ||
           toolManager->activeTool() == ToolType::Eraser)) {
        if (auto *brush = ArtifactApplicationManager::instance()
                              ? ArtifactApplicationManager::instance()->brushTool()
                              : nullptr) {
          const float direction =
              event->key() == Qt::Key_BracketRight ? 1.0f : -1.0f;
          const auto modifiers = event->modifiers();
          const bool shift = modifiers.testFlag(Qt::ShiftModifier);
          const bool control = modifiers.testFlag(Qt::ControlModifier);
          const bool alt = modifiers.testFlag(Qt::AltModifier);
          if (shift && control && alt) {
            brush->setSpacing(brush->spacing() + direction * 0.05f);
          } else if (shift && alt) {
            brush->setAngle(brush->angle() + direction * 15.0f);
          } else if (control && alt) {
            brush->setRoundness(brush->roundness() + direction * 0.05f);
          } else if (alt) {
            brush->setHardness(brush->hardness() + direction * 0.05f);
          } else if (shift) {
            brush->setFlow(brush->flow() + direction * 0.05f);
          } else if (control) {
            brush->setOpacity(brush->opacity() + direction * 0.05f);
          } else {
            brush->setRadius(brush->radius() + direction * 2.0f);
          }
          event->accept();
          return;
        }
      }
      if (toolManager && toolManager->activeTool() == ToolType::RigWeight) {
        const float direction =
            event->key() == Qt::Key_BracketRight ? 1.0f : -1.0f;
        if (event->modifiers().testFlag(Qt::ShiftModifier)) {
          controller_->adjustRigWeightBrushFlow(direction * 0.05f);
        } else if (event->modifiers().testFlag(Qt::ControlModifier)) {
          controller_->adjustRigWeightBrush(0.0f, direction * 0.05f);
        } else {
          controller_->adjustRigWeightBrush(direction * 3.0f);
        }
        event->accept();
        return;
      }
      if (toolManager && toolManager->activeTool() == ToolType::TrackPoint) {
        if (auto *gizmo = controller_->trackerGizmo()) {
          auto state = gizmo->state();
          const float delta = event->key() == Qt::Key_BracketRight ? 2.0f : -2.0f;
          const bool searchSize = event->modifiers().testFlag(Qt::ShiftModifier);
          if (searchSize) {
            state.outerHalfW = std::max(state.innerHalfW + 2.0f,
                                        state.outerHalfW + delta);
            state.outerHalfH = std::max(state.innerHalfH + 2.0f,
                                        state.outerHalfH + delta);
          } else {
            state.innerHalfW = std::clamp(
                state.innerHalfW + delta, 2.0f,
                std::max(2.0f, state.outerHalfW - 2.0f));
            state.innerHalfH = std::clamp(
                state.innerHalfH + delta, 2.0f,
                std::max(2.0f, state.outerHalfH - 2.0f));
          }
          gizmo->setState(state);
          auto &config = ArtifactCore::LayeredConfigStore::instance();
          config.setValue(QStringLiteral("Viewport/TrackPoint/FeatureWidth"),
                          state.innerHalfW * 2.0f);
          config.setValue(QStringLiteral("Viewport/TrackPoint/FeatureHeight"),
                          state.innerHalfH * 2.0f);
          config.setValue(QStringLiteral("Viewport/TrackPoint/SearchWidth"),
                          state.outerHalfW * 2.0f);
          config.setValue(QStringLiteral("Viewport/TrackPoint/SearchHeight"),
                          state.outerHalfH * 2.0f);
          controller_->markRenderDirty();
          event->accept();
          return;
        }
      }
      if (toolManager && toolManager->activeTool() == ToolType::MotionSketch) {
        if (auto *motionSketch = ArtifactApplicationManager::instance()
                                     ? ArtifactApplicationManager::instance()
                                           ->motionSketchTool()
                                     : nullptr) {
          const bool increase = event->key() == Qt::Key_BracketRight;
          if (event->modifiers().testFlag(Qt::ShiftModifier)) {
            const float delta = increase ? 5.0f : -5.0f;
            motionSketch->setSampleRate(motionSketch->sampleRate() + delta);
            ArtifactCore::LayeredConfigStore::instance().setValue(
                QStringLiteral("Viewport/MotionSketch/SampleRate"),
                motionSketch->sampleRate());
          } else {
            const float delta = increase ? 0.1f : -0.1f;
            motionSketch->setSmoothing(motionSketch->smoothing() + delta);
            ArtifactCore::LayeredConfigStore::instance().setValue(
                QStringLiteral("Viewport/MotionSketch/Smoothing"),
                motionSketch->smoothing() * 100.0f);
          }
          event->accept();
          return;
        }
      }
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_B &&
        event->modifiers() == Qt::NoModifier) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && toolManager->activeTool() == ToolType::RigSelect) {
        toolManager->setActiveTool(ToolType::RigWeight);
        if (controller_) {
          controller_->setInfoOverlayText(
              QStringLiteral("Weight Paint"),
              QStringLiteral("RigWeight tool enabled"));
        }
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_W &&
        event->modifiers() == Qt::NoModifier) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && toolManager->activeTool() == ToolType::MotionSketch) {
        if (auto *motionSketch = ArtifactApplicationManager::instance()
                                     ? ArtifactApplicationManager::instance()
                                           ->motionSketchTool()
                                     : nullptr) {
          motionSketch->setShowWireframe(!motionSketch->showWireframe());
          ArtifactCore::LayeredConfigStore::instance().setValue(
              QStringLiteral("Viewport/MotionSketch/ShowWireframe"),
              motionSketch->showWireframe());
          event->accept();
          return;
        }
      }
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_B &&
        event->modifiers() == Qt::NoModifier) {
      if (auto *toolManager = ArtifactApplicationManager::instance()
                                  ? ArtifactApplicationManager::instance()->toolManager()
                                  : nullptr;
          toolManager && toolManager->activeTool() == ToolType::MotionSketch) {
        if (auto *motionSketch = ArtifactApplicationManager::instance()
                                     ? ArtifactApplicationManager::instance()
                                           ->motionSketchTool()
                                     : nullptr) {
          motionSketch->setShowBackground(!motionSketch->showBackground());
          ArtifactCore::LayeredConfigStore::instance().setValue(
              QStringLiteral("Viewport/MotionSketch/ShowBackground"),
              motionSketch->showBackground());
          event->accept();
          return;
        }
      }
    }
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        controller_ && controller_->isPieMenuOverlayVisible()) {
      controller_->cancelPieMenuOverlay();
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        controller_ && controller_->isViewportOverlayVisible()) {
      hideViewportOverlay();
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
        !controller_->isPieMenuOverlayVisible() &&
        !controller_->isViewportOverlayVisible()) {
      if (controller_) {
        auto* app = ArtifactApplicationManager::instance();
        if (controller_ && controller_->cancelCloneStamp()) {
          event->accept();
          return;
        }
        if (controller_ && controller_->cancelBrushStroke()) {
          event->accept();
          return;
        }
        if (app && app->motionSketchTool() && app->motionSketchTool()->isSketching()) {
          controller_->cancelMotionSketch();
        }
        event->accept();
        return;
      }
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_K &&
        event->modifiers().testFlag(Qt::ControlModifier)) {
      showCommandPalette();
      event->accept();
      return;
    }

    if (event->key() == Qt::Key_Tab && !event->isAutoRepeat() &&
        event->modifiers().testFlag(Qt::ShiftModifier)) {
      if (auto *owner = qobject_cast<ArtifactCompositionEditor *>(parentWidget())) {
        owner->toggleViewportToolboxes();
      }
      event->accept();
      return;
    }

    if (ArtifactCore::ShortcutBindings::instance().matchesInContext(event, ArtifactCore::ShortcutId::CompositionViewportPieMenu, QStringLiteral("Viewport.Composition"))) {
      showPieMenu();
      event->accept();
      return;
    }

    if (!event->isAutoRepeat() &&
        ArtifactCore::ShortcutBindings::instance().matchesInContext(event, ArtifactCore::ShortcutId::PlaybackToggle, QStringLiteral("Viewport.Composition"))) {
      spacePressed_ = true;
      didSpacePan_ = false;
      setCursor(Qt::OpenHandCursor);
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_F12) {
      if (controller_) {
        saveCurrentFrame(controller_);
      }
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() &&
        (event->key() == Qt::Key_BracketLeft ||
         event->key() == Qt::Key_BracketRight)) {
      auto *selection = ArtifactLayerSelectionManager::instance();
      const auto comp = currentComposition();
      if (selection && comp) {
        const auto layers = comp->allLayerRef();
        if (!layers.isEmpty()) {
          const bool reverse = event->key() == Qt::Key_BracketLeft;
          const auto current = selection->currentLayer();
          int currentIndex = -1;
          if (current) {
            for (int i = 0; i < layers.size(); ++i) {
              if (layers[i] == current) {
                currentIndex = i;
                break;
              }
            }
          }
          if (currentIndex < 0) {
            currentIndex = reverse ? layers.size() : -1;
          }
          const int step = reverse ? -1 : 1;
          int nextIndex = currentIndex + step;
          if (nextIndex < 0) {
            nextIndex = layers.size() - 1;
          } else if (nextIndex >= layers.size()) {
            nextIndex = 0;
          }
          if (nextIndex >= 0 && nextIndex < layers.size() && layers[nextIndex]) {
            selection->selectLayer(layers[nextIndex]);
            event->accept();
            return;
          }
        }
      }
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_P) {
      beginTemporaryPlayback();
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_M &&
        event->modifiers().testFlag(Qt::ControlModifier) &&
        event->modifiers().testFlag(Qt::ShiftModifier) &&
        event->modifiers().testFlag(Qt::AltModifier)) {
      const auto layer = currentLayer();
      auto *editor = qobject_cast<ArtifactCompositionEditor *>(parentWidget());
      if (controller_ && layer &&
          controller_->cyclePresetLayerMaskForLayer(layer, true)) {
        if (editor && editor->renderController()) {
          editor->renderController()->setGizmoMode(TransformGizmo::Mode::Move);
          editor->renderController()->setLineDebugKindVisible(LineDebugKind::MaskPath, true);
          editor->renderController()->setLineDebugKindVisible(LineDebugKind::MaskHandle, true);
        }
      }
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_M &&
        event->modifiers().testFlag(Qt::ControlModifier) &&
        event->modifiers().testFlag(Qt::ShiftModifier)) {
      const auto layer = currentLayer();
      auto *editor = qobject_cast<ArtifactCompositionEditor *>(parentWidget());
      if (controller_ && layer &&
          controller_->createFullLayerMaskForLayer(layer)) {
        if (editor && editor->renderController()) {
          editor->renderController()->setGizmoMode(TransformGizmo::Mode::Move);
          editor->renderController()->setLineDebugKindVisible(LineDebugKind::MaskPath, true);
          editor->renderController()->setLineDebugKindVisible(LineDebugKind::MaskHandle, true);
        }
      }
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_M) {
      const auto now = std::chrono::steady_clock::now();
      const bool isDoublePress =
          lastMaskShortcutPressValid_ &&
          (now - lastMaskShortcutPressTime_) <= std::chrono::milliseconds(450);
      lastMaskShortcutPressTime_ = now;
      lastMaskShortcutPressValid_ = true;

      auto *editor = qobject_cast<ArtifactCompositionEditor *>(parentWidget());
      if (editor && editor->renderController()) {
        editor->renderController()->setGizmoMode(TransformGizmo::Mode::Move);
      }
      if (controller_) {
        if (editor && editor->renderController()) {
          editor->renderController()->setLineDebugKindVisible(LineDebugKind::MaskPath, true);
          editor->renderController()->setLineDebugKindVisible(LineDebugKind::MaskHandle, true);
        }
        if (isDoublePress) {
          controller_->setLineDebugKindVisible(LineDebugKind::MaskHandle, true);
        }
      }
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_F && !event->isAutoRepeat()) {
      auto *editor = qobject_cast<ArtifactCompositionEditor *>(parentWidget());
      const bool isMaskTool = editor && editor->renderController() &&
                               editor->renderController()->gizmoMode() == TransformGizmo::Mode::Move;
      if (controller_ && isMaskTool) {
        const bool nextVisible =
            !controller_->isLineDebugKindVisible(LineDebugKind::MaskHandle);
        controller_->setLineDebugKindVisible(LineDebugKind::MaskHandle,
                                             nextVisible);
        if (nextVisible) {
          controller_->setLineDebugKindVisible(LineDebugKind::MaskPath, true);
        }
        event->accept();
        return;
      }
      if (controller_) {
        controller_->focusSelectedLayer();
      }
      event->accept();
      return;
    }
    // Viewport.Composition owns these configurable transform bindings. Resolve
    // them only in the focused viewport instead of registering application-wide
    // QAction shortcuts that would shadow timeline and editor-panel tools.
    // In this viewport they select the persistent gizmo; an actual pointer drag
    // owns the modal transform lifecycle and its X/Y/Z, Esc and Enter grammar.
    const auto &shortcutBindings = ArtifactCore::ShortcutBindings::instance();
    const bool selectMoveGizmo = shortcutBindings.matchesInContext(event, ArtifactCore::ShortcutId::CompositionViewportMoveGizmo, QStringLiteral("Viewport.Composition"));
    const bool selectRotateGizmo = shortcutBindings.matchesInContext(event, ArtifactCore::ShortcutId::CompositionViewportRotateGizmo, QStringLiteral("Viewport.Composition"));
    const bool selectScaleGizmo = shortcutBindings.matchesInContext(event, ArtifactCore::ShortcutId::CompositionViewportScaleGizmo, QStringLiteral("Viewport.Composition"));
    if (selectMoveGizmo || selectRotateGizmo || selectScaleGizmo) {
      if (controller_) {
        ToolType transformTool = ToolType::Move;
        if (selectMoveGizmo) {
          controller_->setGizmoMode(TransformGizmo::Mode::Move);
        } else if (selectRotateGizmo) {
          transformTool = ToolType::Rotation;
          controller_->setGizmoMode(TransformGizmo::Mode::Rotate);
        } else {
          transformTool = ToolType::Scale;
          controller_->setGizmoMode(TransformGizmo::Mode::Scale);
        }
        if (auto *toolManager = ArtifactApplicationManager::instance()
                                    ? ArtifactApplicationManager::instance()
                                          ->toolManager()
                                    : nullptr) {
          toolManager->setActiveTool(transformTool);
        }
        modalTransformNumericInput_.clear();
        controller_->setInfoOverlayText(
            QStringLiteral("Transform Gizmo"),
            selectMoveGizmo
                ? QStringLiteral("Move gizmo selected")
                : selectRotateGizmo
                      ? QStringLiteral("Rotate gizmo selected")
                      : QStringLiteral("Scale gizmo selected"));
      }
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() &&
        shortcutBindings.matchesInContext(event, ArtifactCore::ShortcutId::ViewToggleMagnifier, QStringLiteral("Viewport.Composition"))) {
      if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
        settings->setAccessibilityViewportMagnifierEnabled(
            !settings->accessibilityViewportMagnifierEnabled());
      }
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() &&
        shortcutBindings.matchesInContext(event, ArtifactCore::ShortcutId::ViewToggleClippingWarnings, QStringLiteral("Viewport.Composition"))) {
      if (controller_) {
        controller_->setViewportClippingWarningsEnabled(
            !controller_->isViewportClippingWarningsEnabled());
      }
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && (event->key() == Qt::Key_QuoteLeft ||
                                   event->key() == Qt::Key_AsciiTilde)) {
      beginTemporarySolo();
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_H) {
      if (event->modifiers().testFlag(Qt::ShiftModifier)) {
        soloCurrentLayer();
      } else {
        toggleCurrentLayerVisibility();
      }
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_S &&
        event->modifiers().testFlag(Qt::ShiftModifier)) {
      soloCurrentLayer();
      event->accept();
      return;
    }
    if (!event->isAutoRepeat() && event->key() == Qt::Key_C &&
        event->modifiers().testFlag(Qt::ControlModifier) &&
        event->modifiers().testFlag(Qt::AltModifier)) {
      centerCurrentLayer();
      event->accept();
      return;
    }
    const auto *activeToolManager = ArtifactApplicationManager::instance()
        ? ArtifactApplicationManager::instance()->toolManager()
        : nullptr;
    const bool maskToolActive = activeToolManager &&
        activeToolManager->activeTool() == ToolType::Pen;
    if (!event->isAutoRepeat() && !maskToolActive &&
        ArtifactCore::ShortcutBindings::instance().matchesInContext(event, ArtifactCore::ShortcutId::LayerDeleteSelected, QStringLiteral("Viewport.Composition"))) {
      auto *svc = ArtifactProjectService::instance();
      auto *active = ArtifactActiveContextService::instance();
      auto *selection = ArtifactLayerSelectionManager::instance();
      const auto selectedLayers = selection ? selection->selectedLayers()
                                            : QSet<ArtifactAbstractLayerPtr>{};
      const auto currentComp =
          active ? active->activeComposition() : ArtifactCompositionPtr{};
      if (svc && currentComp && !selectedLayers.isEmpty()) {
        if (selectedLayers.size() > 1) {
          for (const auto &layer : selectedLayers) {
            if (layer) {
              svc->removeLayerFromComposition(currentComp->id(), layer->id());
            }
          }
        } else if (const auto currentLayer = selection
                                                 ? selection->currentLayer()
                                                 : ArtifactAbstractLayerPtr{};
                   currentLayer) {
          svc->removeLayerFromComposition(currentComp->id(),
                                          currentLayer->id());
        }
        event->accept();
        return;
      }
    }
    QWidget::keyPressEvent(event);
  }

   void keyReleaseEvent(QKeyEvent *event) override {
     if (viewportNavigationActive() &&
         handleViewportNavigationKeyRelease(event)) {
       return;
     }
     if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
         controller_ && controller_->isPieMenuOverlayVisible()) {
       controller_->cancelPieMenuOverlay();
       event->accept();
       return;
     }
     if (event->key() == Qt::Key_Escape && !event->isAutoRepeat() &&
         controller_ && controller_->isViewportOverlayVisible()) {
       hideViewportOverlay();
       event->accept();
       return;
     }

     if (event->key() == Qt::Key_Tab && !event->isAutoRepeat()) {
        if (controller_ && controller_->isPieMenuOverlayVisible()) {
          controller_->confirmPieMenuOverlaySelection();
        }
        event->accept();
        return;
      }

      if (!event->isAutoRepeat() &&
          ArtifactCore::ShortcutBindings::instance().matchesInContext(event, ArtifactCore::ShortcutId::PlaybackToggle, QStringLiteral("Viewport.Composition"))) {
        const bool receivedPlaybackPress = spacePressed_;
        spacePressed_ = false;
        // A global shortcut may consume Space press before this widget sees it.
        // In that case this release must not issue a second toggle and pause
        // playback that the global action just started.
        const bool shouldTogglePlayback = receivedPlaybackPress && !didSpacePan_;
        didSpacePan_ = false;
        if (!isPanningWithMiddle_) {
          isPanning_ = false;
          clearNavigationFeedback();
        }
        if (controller_) {
          controller_->finishViewportInteraction();
        }
        ArtifactAudioScrubController::instance().stopScrub();
        unsetCursor();
       if (controller_) {
         setCursor(controller_->cursorShapeForViewportPos(
             ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                 mapFromGlobal(QCursor::pos()))));
       }
       if (shouldTogglePlayback) {
         executePlaybackToggleAction();
       }
       event->accept();
       return;
     }
     if (!event->isAutoRepeat() && (event->key() == Qt::Key_QuoteLeft ||
                                    event->key() == Qt::Key_AsciiTilde)) {
       restoreTemporarySolo();
       event->accept();
       return;
     }
     if (!event->isAutoRepeat() && event->key() == Qt::Key_P) {
       restoreTemporaryPlayback();
       event->accept();
       return;
     }
     QWidget::keyReleaseEvent(event);
   }

   // ============================================================
   // Debug: Event filter to trace mouse events
   // ============================================================
   bool eventFilter(QObject *obj, QEvent *event) override {
     static const QEvent::Type mouseTypes[] = {
         QEvent::MouseButtonPress,
         QEvent::MouseButtonRelease,
         QEvent::MouseMove,
         QEvent::Wheel,
         QEvent::HoverMove,
         QEvent::HoverEnter,
         QEvent::HoverLeave
     };
     for (QEvent::Type t : mouseTypes) {
       if (event->type() == t) {
         QString objName = obj ? obj->objectName() : QString("<null>");
         if (objName.isEmpty()) {
           objName = obj ? obj->metaObject()->className() : QString("<null>");
         }
         qCDebug(compositionViewLog)
             << "[EVENT]" << event->type()
             << "obj:" << objName
             << "visible:" << (obj && obj->isWidgetType() ? (qobject_cast<QWidget*>(obj)->isVisible() ? "true" : "false") : "n/a");
         break;
       }
     }
     return QWidget::eventFilter(obj, event);
   }

 private:
  struct TemporarySoloState {
    LayerID layerId;
    bool solo = false;
  };

  ArtifactAbstractLayerPtr currentLayer() const {
    auto *selection = ArtifactLayerSelectionManager::instance();
    return selection ? selection->currentLayer() : ArtifactAbstractLayerPtr{};
  }

  ArtifactCompositionPtr currentComposition() const {
    auto *active = ArtifactActiveContextService::instance();
    return active ? active->activeComposition() : ArtifactCompositionPtr{};
  }

  void beginTemporarySolo() {
    if (temporarySoloActive_) {
      return;
    }
    auto *svc = ArtifactProjectService::instance();
    const auto comp = currentComposition();
    const auto layer = currentLayer();
    if (!svc || !comp || !layer) {
      return;
    }

    temporarySoloStates_.clear();
    const auto &layers = comp->allLayerRef();
    temporarySoloStates_.reserve(layers.size());
    for (const auto &candidate : layers) {
      if (!candidate) {
        continue;
      }
      temporarySoloStates_.push_back({candidate->id(), candidate->isSolo()});
    }

    temporarySoloActive_ = true;
    svc->smartSoloOnlyLayerInCurrentComposition(layer->id());
  }

  void beginTemporaryPlayback() {
    if (temporaryPlaybackActive_) {
      return;
    }
    auto *playback = ArtifactPlaybackService::instance();
    if (!playback || playback->isPlaying()) {
      return;
    }
    temporaryPlaybackActive_ = true;
    playback->play();
    if (controller_) {
      controller_->start();
    }
  }

  void togglePlaybackPreview() {
    auto *playback = ArtifactPlaybackService::instance();
    if (!playback) {
      qWarning() << "[PlaybackUI] toggle rejected: playback service unavailable";
      return;
    }
    const auto composition = currentComposition();
    qInfo() << "[PlaybackUI] togglePlaybackPreview"
            << "isPlaying=" << playback->isPlaying()
            << "state=" << static_cast<int>(playback->state())
            << "currentFrame=" << playback->currentFrame().framePosition()
            << "composition="
            << (composition ? composition->id().toString()
                            : QStringLiteral("null"))
            << "controller=" << (controller_ ? "available" : "null");
    if (playback->isPlaying()) {
      playback->pause();
      return;
    }
    playback->play();
    if (controller_) {
      controller_->start();
    }
  }

  void executePlaybackToggleAction() {
    auto *actions = ArtifactCore::ActionManager::instance();
    if (actions &&
        actions->getAction(QStringLiteral("playback.play_pause"))) {
      actions->executeAction(QStringLiteral("playback.play_pause"));
      return;
    }
    togglePlaybackPreview();
  }

  void restoreTemporarySolo() {
    if (!temporarySoloActive_) {
      return;
    }
    auto *svc = ArtifactProjectService::instance();
    const auto comp = currentComposition();
    if (!svc || !comp) {
      temporarySoloActive_ = false;
      temporarySoloStates_.clear();
      return;
    }

    for (const auto &state : temporarySoloStates_) {
      if (state.layerId.isNil()) {
        continue;
      }
      svc->setLayerSoloInCurrentComposition(state.layerId, state.solo);
    }
    temporarySoloActive_ = false;
    temporarySoloStates_.clear();
  }

  void restoreTemporaryPlayback() {
    if (!temporaryPlaybackActive_) {
      return;
    }
    auto *playback = ArtifactPlaybackService::instance();
    if (playback && playback->isPlaying()) {
      playback->stop();
    }
    if (controller_) {
      controller_->stop();
    }
    temporaryPlaybackActive_ = false;
  }

  void toggleCurrentLayerVisibility() {
    const auto layer = currentLayer();
    if (!layer) return;
    auto command = std::make_unique<SetLayerVisibilityCommand>(
        layer, !layer->isVisible());
    bool applied = false;
    if (auto* manager = UndoManager::instance()) {
      applied = manager->push(std::move(command));
    } else {
      command->redo();
      applied = command->lastOperationSucceeded();
    }
    if (!applied) {
      return;
    }
  }

  void soloCurrentLayer() {
    auto *svc = ArtifactProjectService::instance();
    const auto layer = currentLayer();
    if (!svc || !layer) {
      return;
    }
    svc->smartSoloOnlyLayerInCurrentComposition(layer->id());
  }

  void centerCurrentLayer() {
    auto *svc = ArtifactProjectService::instance();
    const auto comp = currentComposition();
    const auto layer = currentLayer();
    if (!svc || !comp || !layer) {
      return;
    }

    const QSize compSize = comp->settings().compositionSize();
    const float compCenterX =
        static_cast<float>(compSize.width() > 0 ? compSize.width() : 1920) *
        0.5f;
    const float compCenterY =
        static_cast<float>(compSize.height() > 0 ? compSize.height() : 1080) *
        0.5f;

    const auto current = layer->position3D();
    const float deltaX = compCenterX - current.x;
    const float deltaY = compCenterY - current.y;
    if (std::abs(deltaX) <= 0.0001f && std::abs(deltaY) <= 0.0001f) {
      return;
    }
    const auto playback = ArtifactPlaybackService::instance();
    const auto currentFrame = playback
        ? playback->currentFrame()
        : comp->framePosition();
    auto* manager = UndoManager::instance();
    auto command = std::make_unique<MoveLayerCommand>(
        layer, deltaX, deltaY, currentFrame.framePosition());
    bool applied = false;
    if (manager) {
      applied = manager->push(std::move(command));
    } else {
      command->redo();
      applied = command->lastOperationSucceeded();
    }
    if (!applied) {
      return;
    }
  }

  QVector<TemporarySoloState> temporarySoloStates_;
  bool temporarySoloActive_ = false;
  bool temporaryPlaybackActive_ = false;
  void scheduleInitialFit() {
    if (!pendingInitialFit_) {
      return;
    }
    if (resizePending_) {
      QTimer::singleShot(50, this, [this]() { scheduleInitialFit(); });
      return;
    }
    QTimer::singleShot(0, this, [this]() {
      if (!pendingInitialFit_ || !controller_ || !isVisible() ||
          !controller_->isInitialized()) {
        if (pendingInitialFit_) {
          QTimer::singleShot(50, this, [this]() { scheduleInitialFit(); });
        }
        return;
      }
      if (width() <= 64 || height() <= 64) {
        QTimer::singleShot(50, this, [this]() { scheduleInitialFit(); });
        return;
      }
      controller_->zoomFill();
      pendingInitialFit_ = false;
      // Fill完了後にrenderingスタート
      controller_->markRenderDirty();
      if (autoStartPending_) {
        autoStartPending_ = false;
        controller_->start();
      }
    });
  }

  bool autoStartPending_ = false;

  void showPieMenu() {
    if (!controller_)
      return;

    PieMenuModel model;
    model.title.clear();

    auto *toolManager =
        ArtifactApplicationManager::instance()
            ? ArtifactApplicationManager::instance()->toolManager()
            : nullptr;

    // Selection Tool
    model.items.push_back(
        {"Select", loadIconWithFallback("MaterialVS/neutral/select.svg"),
         "tool.select", true, false, [toolManager]() {
           if (toolManager)
             toolManager->setActiveTool(ToolType::Selection);
         }});

    // Hand Tool
    model.items.push_back({"Hand",
                           loadIconWithFallback("MaterialVS/neutral/hand.svg"),
                           "tool.hand", true, false, [toolManager]() {
                             if (toolManager)
                               toolManager->setActiveTool(ToolType::Hand);
                           }});

    // Pen / Mask Tool
    model.items.push_back({"Pen",
                           loadIconWithFallback("MaterialVS/neutral/draw.svg"),
                           "tool.mask", true, false, [this, toolManager]() {
                             if (toolManager)
                               toolManager->setActiveTool(ToolType::Pen);
                             controller_->setLineDebugKindVisible(
                                 LineDebugKind::MaskPath, true);
                             controller_->setLineDebugKindVisible(
                                 LineDebugKind::MaskHandle, true);
                             controller_->markRenderDirty();
                           }});

    // Zoom Fit
    model.items.push_back(
        {"Fit", loadIconWithFallback("MaterialVS/neutral/fit.svg"), "view.fit",
         true, false, [this]() { controller_->zoomFit(); }});

    // Zoom 100%
    model.items.push_back(
        {"100%", loadIconWithFallback("MaterialVS/neutral/zoom_100.svg"),
         "view.100", true, false, [this]() { controller_->zoom100(); }});

    // Reset View
    model.items.push_back(
        {"Reset", loadIconWithFallback("MaterialVS/neutral/reset.svg"),
         "view.reset", true, false, [this]() { controller_->resetView(); }});

    // Grid Toggle
    model.items.push_back(
        {"Grid", loadIconWithFallback("MaterialVS/neutral/grid.svg"),
         "display.grid", true, controller_->isShowGrid(),
         [this]() {
           const bool next = !controller_->isShowGrid();
           controller_->setShowGrid(next);
           if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
             settings->setCompositionShowGrid(next);
           }
         }});

    // Safe Area Toggle
    model.items.push_back(
        {"Safe Area", loadIconWithFallback("MaterialVS/neutral/safe_area.svg"),
         "display.safeArea", true, controller_->isShowSafeMargins(), [this]() {
           const bool next = !controller_->isShowSafeMargins();
           controller_->setShowSafeMargins(next);
           if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
             settings->setCompositionShowSafeMargins(next);
           }
         }});

    controller_->showPieMenuOverlay(
        model, ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                   mapFromGlobal(QCursor::pos())));
  }

  void saveCurrentFrame(CompositionRenderController *controller) {
    auto comp = controller->composition();
    if (!comp)
      return;

    auto *svc = ArtifactProjectService::instance();
    if (!svc)
      return;

    const auto selection = ArtifactLayerSelectionManager::instance();
    const ArtifactAbstractLayerPtr selectedLayer =
        selection ? selection->currentLayer() : ArtifactAbstractLayerPtr{};
    const ArtifactAbstractLayerPtr controllerLayer =
        !controller->selectedLayerId().isNil() ? comp->layerById(controller->selectedLayerId())
                                               : ArtifactAbstractLayerPtr{};
    const ArtifactAbstractLayerPtr targetLayer =
        selectedLayer ? selectedLayer : controllerLayer;

    qDebug() << "Debug: F12 pressed. Attempting to save selected layer..."
             << (targetLayer ? targetLayer->id().toString() : QStringLiteral("<none>"));

    QDir dir(QStringLiteral("test"));
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
      qWarning() << "Failed to create test directory.";
      return;
    }

    QImage img = selectedLayerDebugImage(targetLayer);
    if (img.isNull()) {
      img = captureCompositionScreenshot(controller, nullptr);
    }
    if (img.isNull()) {
      qWarning() << "No debug image available for selected layer.";
      return;
    }

    const QString layerTag = targetLayer
                                 ? targetLayer->id().toString()
                                 : QStringLiteral("composition");
    const QString path = QStringLiteral("test/frame_%1_%2.png")
                             .arg(layerTag)
                             .arg(comp->framePosition().framePosition());
    if (img.save(path)) {
      qDebug() << "Successfully saved debug frame to:" << path;
    } else {
      qWarning() << "Failed to save image to:" << path;
    }
  }

  bool maskNavigationLocked() const {
    const auto *app = ArtifactApplicationManager::instance();
    const auto *toolManager = app ? app->toolManager() : nullptr;
    if (toolManager && toolManager->activeTool() == ToolType::Pen) {
      return true;
    }
    return controller_ && controller_->hasPendingMaskEdit();
  }

  CompositionRenderController *controller_ = nullptr;
  std::function<void()> resizeCallback_;
  bool isPanning_ = false;
  bool isPanningWithMiddle_ = false;
  bool panMomentumActive_ = false;
  QPointF panVelocityPerMs_;
  std::chrono::steady_clock::time_point lastPanSampleAt_{};
  bool isAltOrbiting_ = false;
  bool isAltZooming_ = false;
  bool nativePointerCaptureActive_ = false;
  bool nativeControllerDragActive_ = false;
  bool spacePressed_ = false;
  bool didSpacePan_ = false;
  NavigationFeedbackMode navigationFeedbackMode_ =
      NavigationFeedbackMode::None;
  quint64 navigationFeedbackGeneration_ = 0;
  std::chrono::steady_clock::time_point lastMaskShortcutPressTime_{};
  bool lastMaskShortcutPressValid_ = false;
  QString modalTransformNumericInput_;
  bool pendingInitialFit_ = true;
  QTimer *resizeDebounceTimer_ = nullptr;
  QSize pendingResizeSize_;
  bool resizePending_ = false;
  QPointF lastMousePos_;
  QPointF orbitDragStartPos_;
  QQuaternion orbitDragStartOrientation_;

  // Experimental Fly / Walk navigation input state. The movement keys are
  // tracked as held bits so the controller can advance the camera on its
  // render tick instead of once per key event.
  unsigned viewportNavigationKeys_ = 0;
  // Looking is a deliberate left-button drag so plain hover keeps driving the
  // regular gizmo / overlay hit-testing path.
  bool viewportNavigationLooking_ = false;
  bool viewportNavigationLookSampleValid_ = false;
  QPointF viewportNavigationLookLastPos_;

  enum ViewportNavigationKey : unsigned {
    ViewportNavigationForwardKey = 1u << 0,
    ViewportNavigationBackKey = 1u << 1,
    ViewportNavigationLeftKey = 1u << 2,
    ViewportNavigationRightKey = 1u << 3,
    ViewportNavigationUpKey = 1u << 4,
    ViewportNavigationDownKey = 1u << 5,
  };

  bool viewportNavigationActive() const {
    return controller_ &&
           controller_->viewportNavigationMode() !=
               CompositionRenderController::ViewportNavigationMode::Off;
  }

  // The command palette takes keyboard focus to close, so restoring focus to
  // the viewport has to happen after the palette's own close handling. The
  // immediate setFocus() covers the case where the palette keeps the
  // viewport focused (or the command is run from another surface).
  void focusViewportAfterPalette() {
    setFocus(Qt::OtherFocusReason);
    QTimer::singleShot(0, this, [this]() {
      setFocus(Qt::OtherFocusReason);
    });
  }

  void applyViewportNavigationInput(const Qt::KeyboardModifiers &modifiers) {
    if (!controller_) {
      return;
    }
    const float forward =
        (viewportNavigationKeys_ & ViewportNavigationForwardKey ? 1.0f : 0.0f) -
        (viewportNavigationKeys_ & ViewportNavigationBackKey ? 1.0f : 0.0f);
    const float strafe =
        (viewportNavigationKeys_ & ViewportNavigationRightKey ? 1.0f : 0.0f) -
        (viewportNavigationKeys_ & ViewportNavigationLeftKey ? 1.0f : 0.0f);
    const float lift =
        (viewportNavigationKeys_ & ViewportNavigationUpKey ? 1.0f : 0.0f) -
        (viewportNavigationKeys_ & ViewportNavigationDownKey ? 1.0f : 0.0f);
    controller_->setViewportNavigationMoveInput(forward, strafe, lift);
    controller_->setViewportNavigationSpeedScale(
        modifiers.testFlag(Qt::ShiftModifier) ? 4.0f : 1.0f);
    controller_->markRenderDirty();
  }

  void resetViewportNavigationInput() {
    viewportNavigationKeys_ = 0;
    viewportNavigationLooking_ = false;
    viewportNavigationLookSampleValid_ = false;
    if (QWidget::mouseGrabber() == this) {
      releaseMouse();
    }
    if (controller_) {
      controller_->setViewportNavigationMoveInput(0.0f, 0.0f, 0.0f);
      controller_->setViewportNavigationSpeedScale(1.0f);
    }
  }

  static unsigned viewportNavigationKeyBit(const int key) {
    switch (key) {
    case Qt::Key_W: return ViewportNavigationForwardKey;
    case Qt::Key_S: return ViewportNavigationBackKey;
    case Qt::Key_A: return ViewportNavigationLeftKey;
    case Qt::Key_D: return ViewportNavigationRightKey;
    case Qt::Key_E: return ViewportNavigationUpKey;
    case Qt::Key_Q: return ViewportNavigationDownKey;
    default: return 0u;
    }
  }

  bool handleViewportNavigationKeyPress(QKeyEvent *event) {
    if (!event || !controller_) {
      return false;
    }
    if (event->isAutoRepeat()) {
      return true;
    }
    if (event->key() == Qt::Key_Escape) {
      resetViewportNavigationInput();
      controller_->endViewportNavigation();
      unsetCursor();
      event->accept();
      return true;
    }
    if (event->key() == Qt::Key_Shift) {
      applyViewportNavigationInput(event->modifiers());
      event->accept();
      return true;
    }
    const unsigned keyBit = viewportNavigationKeyBit(event->key());
    if (keyBit == 0u) {
      return false;
    }
    viewportNavigationKeys_ |= keyBit;
    applyViewportNavigationInput(event->modifiers());
    event->accept();
    return true;
  }

  bool handleViewportNavigationKeyRelease(QKeyEvent *event) {
    if (!event || !controller_) {
      return false;
    }
    if (event->isAutoRepeat()) {
      return true;
    }
    if (event->key() == Qt::Key_Shift) {
      applyViewportNavigationInput(event->modifiers());
      event->accept();
      return true;
    }
    const unsigned keyBit = viewportNavigationKeyBit(event->key());
    if (keyBit == 0u) {
      return false;
    }
    viewportNavigationKeys_ &= ~keyBit;
    applyViewportNavigationInput(event->modifiers());
    event->accept();
    return true;
  }

  // Look only while the left button is held; a plain move must fall through so
  // hover, gizmo highlighting and overlay hit-testing keep working.
  bool handleViewportNavigationMouseLook(const QPointF &position) {
    if (!viewportNavigationActive() || !viewportNavigationLooking_) {
      return false;
    }
    if (viewportNavigationLookSampleValid_) {
      const QPointF delta = position - viewportNavigationLookLastPos_;
      if (!delta.isNull()) {
        controller_->addViewportNavigationLook(
            static_cast<float>(delta.x()) * 0.25f,
            static_cast<float>(-delta.y()) * 0.25f);
      }
    }
    viewportNavigationLookLastPos_ = position;
    viewportNavigationLookSampleValid_ = true;
    return true;
  }
  // D&D オーバーレイ
  bool dropOverlayVisible_ = false;
  QString dropCandidateLabel_;
  QRectF dropGhostRect_;
  QString dropGhostTitle_;
  QString dropGhostHint_;
  QTimer *pendingDropTimer_ = nullptr;
  std::deque<PendingDroppedAsset> pendingDroppedAssets_;
  bool processingDroppedAssets_ = false;
  QWidget *overlayWidget_ = nullptr;
  std::function<void()> activatedCallback_;
  std::function<void(const QQuaternion &)> viewportOrientationChangedCallback_;
  QVector<std::function<void()>> viewportOverlayActions_;
  QVector<bool> viewportOverlayEnabledStates_;
  std::function<void()> lastRepeatableAction_;
  QString lastRepeatableActionLabel_;
  QJsonObject lastRecipeDescriptor_;
  QHash<QString, std::function<void()>> actionRecipes_;
  // 動画ファイルのキャンバスサイズキャッシュ（非同期取得）
  QHash<QString, QSize> videoDimensionCache_;
  QHash<QString, ArtifactCore::FileType> dragFileTypeCache_;
  QString lastDragPath_;
  QPointF lastDragPos_;

  static QString kindLabelForFileType(ArtifactCore::FileType type) {
    switch (type) {
    case ArtifactCore::FileType::Image:
      return QStringLiteral("Image layer");
    case ArtifactCore::FileType::Video:
      return QStringLiteral("Video layer");
    case ArtifactCore::FileType::Audio:
      return QStringLiteral("Audio layer");
    case ArtifactCore::FileType::Model3D:
      return QStringLiteral("3D model layer");
    default:
      return QStringLiteral("Imported layer");
    }
  }

  // キャンバス座標系でのゴーストサイズ（コンポジションピクセル単位）を返す。
  // updateDropPreview 内で renderer->canvasToViewport を通してビューポート座標に変換する。
  QSizeF ghostSizeForFile(const QString &path,
                          ArtifactCore::FileType type) const {
    // コンポジションサイズをフォールバックに使用
    const auto comp = currentComposition();
    const QSize compSz = comp ? comp->settings().compositionSize()
                              : QSize(1920, 1080);
    const double cw = compSz.width() > 0 ? compSz.width() : 1920.0;
    const double ch = compSz.height() > 0 ? compSz.height() : 1080.0;

    if (isSvgShapeFile(path)) {
      return QSizeF(cw * 0.3, ch * 0.3);
    }
    switch (type) {
    case ArtifactCore::FileType::Image: {
      QImageReader reader(path);
      const QSize imageSize = reader.size();
      if (imageSize.isValid()) {
        return QSizeF(imageSize.width(), imageSize.height());
      }
      return QSizeF(cw, ch);
    }
    case ArtifactCore::FileType::Video: {
      // キャッシュがあればそのまま使用
      auto it = videoDimensionCache_.find(path);
      if (it != videoDimensionCache_.end() && it.value().isValid()) {
        return QSizeF(it.value().width(), it.value().height());
      }
      // コンポジションサイズをフォールバックとして返す（非同期で実寸を取得）
      return QSizeF(cw, ch);
    }
    case ArtifactCore::FileType::Audio:
      return QSizeF(cw, ch * 0.08);
    case ArtifactCore::FileType::Model3D:
      return QSizeF(cw * 0.42, ch * 0.42);
    default:
      return QSizeF(cw * 0.4, ch * 0.4);
    }
  }

  // 動画ファイルの実寸を非同期で取得してキャッシュに登録する
  void startVideoDimensionLoad(const QString &path) {
    if (videoDimensionCache_.contains(path)) {
      return; // already cached or loading
    }
    // placeholder to prevent double-launch
    videoDimensionCache_[path] = QSize();
    const QString capturePath = path;
    QPointer<CompositionViewport> self = this;
    std::thread([capturePath, self]() {
      ArtifactCore::FFmpegThumbnailExtractor extractor;
      const auto result =
          extractor.extractThumbnail(ArtifactCore::UniString(capturePath));
      if (!result.success || result.image.isNull()) {
        return;
      }
      const QSize dims = result.image.size();
      // メインスレッドへのコールバックは qApp 経由で安全にポスト
      QMetaObject::invokeMethod(
          qApp,
          [self, capturePath, dims]() {
            if (!self) {
              return;
            }
            self->videoDimensionCache_[capturePath] = dims;
            // ドラッグ中なら即座にゴースト更新
            if (self->lastDragPath_ == capturePath &&
                !self->lastDragPos_.isNull()) {
              self->updateDropPreview(
                  {QUrl::fromLocalFile(capturePath)},
                  self->lastDragPos_);
            }
          },
          Qt::QueuedConnection);
    }).detach();
  }

  void clearDropPreview() {
    dropOverlayVisible_ = false;
    dropCandidateLabel_.clear();
    dropGhostRect_ = QRectF();
    dropGhostTitle_.clear();
    dropGhostHint_.clear();
    lastDragPath_.clear();
    lastDragPos_ = QPointF();
    if (controller_) {
      controller_->clearDropGhostPreview();
    }
  }

  bool isSpatialGizmoDragging() const {
    // Delegate to the controller so the text/content gizmos, which are bound
    // in place of gizmo_/gizmo3D_ for their layer types, also count as an
    // active spatial drag and therefore receive mouse capture.
    return controller_ && controller_->isGizmoDragActive();
  }

  bool isScaleDragActive() const {
    if (!controller_) {
      return false;
    }
    auto *gizmo = controller_->gizmo();
    if (!gizmo || !gizmo->isDragging()) {
      return false;
    }
    switch (gizmo->activeHandle()) {
    case TransformGizmo::HandleType::Scale_TL:
    case TransformGizmo::HandleType::Scale_TR:
    case TransformGizmo::HandleType::Scale_BL:
    case TransformGizmo::HandleType::Scale_BR:
    case TransformGizmo::HandleType::Scale_T:
    case TransformGizmo::HandleType::Scale_B:
    case TransformGizmo::HandleType::Scale_L:
    case TransformGizmo::HandleType::Scale_R:
      return true;
    default:
      return false;
    }
  }

  bool isScaleGhostVisible() const {
    if (!isScaleDragActive()) {
      return false;
    }
    const auto comp = currentComposition();
    if (!comp || !controller_ || !controller_->renderer()) {
      return false;
    }
    const auto layerId = controller_->selectedLayerId();
    return !layerId.isNil() && comp->layerById(layerId) != nullptr;
  }

  void drawScaleGhost(QPainter &p) {
    if (!isScaleGhostVisible()) {
      return;
    }

    const auto comp = currentComposition();
    const auto layerId = controller_->selectedLayerId();
    const auto layer =
        comp ? comp->layerById(layerId) : ArtifactAbstractLayerPtr{};
    if (!layer || !controller_ || !controller_->renderer()) {
      return;
    }

    const QRectF bbox = layer->transformedBoundingBox();
    if (!bbox.isValid() || bbox.isEmpty()) {
      return;
    }

    const auto *renderer = controller_->renderer();
    const auto tl = renderer->canvasToViewport(
        {static_cast<float>(bbox.left()), static_cast<float>(bbox.top())});
    const auto tr = renderer->canvasToViewport(
        {static_cast<float>(bbox.right()), static_cast<float>(bbox.top())});
    const auto bl = renderer->canvasToViewport(
        {static_cast<float>(bbox.left()), static_cast<float>(bbox.bottom())});
    const QRectF viewRect(QPointF(qMin(tl.x, tr.x), qMin(tl.y, bl.y)),
                          QPointF(qMax(tr.x, tl.x), qMax(bl.y, tl.y)));

    const auto &t3 = layer->transform3D();
    const QString text =
        QStringLiteral("Scale  %1%%  x  %2%%")
            .arg(QString::number(t3.scaleX() * 100.0f, 'f', 0))
            .arg(QString::number(t3.scaleY() * 100.0f, 'f', 0));
    const QFontMetrics fm(font());
    const QSize textSize = fm.size(Qt::TextSingleLine, text);
    QRect labelRect(static_cast<int>(viewRect.right()) + 12,
                    static_cast<int>(viewRect.top()) - textSize.height() - 14,
                    textSize.width() + 22, textSize.height() + 12);
    if (labelRect.right() > width() - 8) {
      labelRect.moveRight(width() - 8);
    }
    if (labelRect.left() < 8) {
      labelRect.moveLeft(8);
    }
    if (labelRect.top() < 8) {
      labelRect.moveTop(8);
    }

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(12, 14, 17, 220));
    p.drawRoundedRect(labelRect, 6, 6);
    p.setPen(QColor(230, 235, 240));
    p.drawText(labelRect.adjusted(10, 6, -10, -6),
               Qt::AlignLeft | Qt::AlignVCenter,
               fm.elidedText(text, Qt::ElideRight, labelRect.width() - 20));
  }

  void updateDropPreview(const QList<QUrl> &urls, const QPointF &pos) {
    QString path;
    for (const auto &url : urls) {
      if (!url.isLocalFile()) {
        continue;
      }
      const QString candidate = url.toLocalFile();
      if (QFileInfo(candidate).isDir()) {
        continue;
      }
      path = candidate;
      break;
    }
    if (path.isEmpty()) {
      dropOverlayVisible_ = false;
      dropGhostRect_ = QRectF();
      dropGhostTitle_.clear();
      dropGhostHint_.clear();
      if (controller_) {
        controller_->clearDropGhostPreview();
      }
      return;
    }

    lastDragPath_ = path;
    lastDragPos_ = pos;

    QFileInfo fi(path);
    const bool svgShapeFile = isSvgShapeFile(path);
    ArtifactCore::FileType fileType = ArtifactCore::FileType::Image;
    if (svgShapeFile) {
      fileType = ArtifactCore::FileType::Image;
    } else {
      auto it = dragFileTypeCache_.find(path);
      if (it != dragFileTypeCache_.end()) {
        fileType = it.value();
      } else {
        ArtifactCore::FileTypeDetector detector;
        fileType = detector.detectByExtension(path);
        dragFileTypeCache_.insert(path, fileType);
      }
    }

    const QSizeF canvasSize = ghostSizeForFile(path, fileType);

    const auto *renderer =
        (controller_ && controller_->renderer()) ? controller_->renderer()
                                                  : nullptr;
    if (renderer) {
      const auto cc = renderer->viewportToCanvas(
          {static_cast<float>(pos.x()), static_cast<float>(pos.y())});
      const float hw = static_cast<float>(canvasSize.width() * 0.5);
      const float hh = static_cast<float>(canvasSize.height() * 0.5);
      const auto vpTL = renderer->canvasToViewport({cc.x - hw, cc.y - hh});
      const auto vpBR = renderer->canvasToViewport({cc.x + hw, cc.y + hh});
      const float vpW = std::max(40.0f, vpBR.x - vpTL.x);
      const float vpH = std::max(40.0f, vpBR.y - vpTL.y);
      const float vpCx = (vpTL.x + vpBR.x) * 0.5f;
      const float vpCy = (vpTL.y + vpBR.y) * 0.5f;
      dropGhostRect_ = QRectF(vpCx - vpW * 0.5f, vpCy - vpH * 0.5f,
                               vpW, vpH);
    } else {
      constexpr double kFallbackW = 220.0, kFallbackH = 140.0;
      dropGhostRect_ =
          QRectF(pos.x() - kFallbackW * 0.5, pos.y() - kFallbackH * 0.5,
                 kFallbackW, kFallbackH);
    }

    dropGhostTitle_ =
        fi.fileName().isEmpty() ? fi.completeBaseName() : fi.fileName();
    dropGhostHint_ = svgShapeFile ? QStringLiteral("Shape layer")
                                   : kindLabelForFileType(fileType);
    if (controller_) {
      const QRectF viewportRect =
          renderer ? dropGhostRect_
                   : QRectF(pos.x() - 110.0, pos.y() - 70.0, 220.0, 140.0);
      controller_->setDropGhostPreview(
          toScreenPhysicalBounds2(viewportRect),
          dropGhostTitle_, dropGhostHint_, dropCandidateLabel_);
    }
  }

  void updateDropLabel(const QList<QUrl> &urls) {
    QStringList names;
    for (const auto &url : urls) {
      if (url.isLocalFile()) {
        names.append(QFileInfo(url.toLocalFile()).fileName());
      }
    }
    if (names.size() == 1) {
      dropCandidateLabel_ = names.first();
    } else if (names.size() > 1) {
      dropCandidateLabel_ = QStringLiteral("%1 files").arg(names.size());
    } else {
      dropCandidateLabel_.clear();
    }
  }

private:
  QTimer *readinessTimer_ = nullptr;
  QString pendingReadinessReason_;
  bool readinessScheduled_ = false;
  quintptr lastReadyHostWinId_ = 0;
  QSize lastReadyPhysicalSize_;
  float lastReadyDpr_ = 0.0f;

  void setNavigationFeedback(NavigationFeedbackMode mode,
                             bool transient = false) {
    navigationFeedbackMode_ = mode;
    const quint64 generation = ++navigationFeedbackGeneration_;
    if (overlayWidget_) {
      overlayWidget_->update();
    }
    if (!transient) {
      return;
    }
    QPointer<CompositionViewport> self(this);
    QTimer::singleShot(650, this, [self, generation]() {
      if (!self || self->navigationFeedbackGeneration_ != generation) {
        return;
      }
      self->clearNavigationFeedback();
    });
  }

  void clearNavigationFeedback() {
    navigationFeedbackMode_ = NavigationFeedbackMode::None;
    ++navigationFeedbackGeneration_;
    if (overlayWidget_) {
      overlayWidget_->update();
    }
  }

  void resetSwapChainReadinessTracking() {
    lastReadyHostWinId_ = 0;
    lastReadyPhysicalSize_ = QSize();
    lastReadyDpr_ = 0.0f;
  }
};

class ViewportHudGrip final : public QWidget {
public:
  ViewportHudGrip(QToolBar *hud, QString settingsKey)
      : QWidget(hud), hud_(hud), settingsKey_(std::move(settingsKey)) {
    setFixedWidth(12);
    setCursor(Qt::SizeAllCursor);
    setToolTip(QStringLiteral("Drag to move this viewport toolbar"));
  }

protected:
  void mousePressEvent(QMouseEvent *event) override {
    if (event && event->button() == Qt::LeftButton && hud_) {
      dragging_ = true;
      dragStartGlobal_ = event->globalPosition().toPoint();
      dragStartPosition_ = hud_->pos();
      event->accept();
      return;
    }
    QWidget::mousePressEvent(event);
  }

  void mouseMoveEvent(QMouseEvent *event) override {
    if (!dragging_ || !event || !hud_) {
      QWidget::mouseMoveEvent(event);
      return;
    }
    QPoint position = dragStartPosition_ +
                      event->globalPosition().toPoint() - dragStartGlobal_;
    const QRect bounds = hud_->property("artifactHudViewportBounds").toRect();
    if (bounds.isValid()) {
      position.setX(std::clamp(position.x(), bounds.left(),
                               std::max(bounds.left(), bounds.right() - hud_->width() + 1)));
      position.setY(std::clamp(position.y(), bounds.top(),
                               std::max(bounds.top(), bounds.bottom() - hud_->height() + 1)));
    }
    hud_->move(position);
    event->accept();
  }

  void mouseReleaseEvent(QMouseEvent *event) override {
    if (dragging_ && event && event->button() == Qt::LeftButton && hud_) {
      dragging_ = false;
      const QRect bounds = hud_->property("artifactHudViewportBounds").toRect();
      const QPoint offset = hud_->pos() - bounds.topLeft();
      hud_->setProperty("artifactHudOffset", offset);
      ArtifactCore::LayeredConfigStore::instance().setValue(settingsKey_, offset);
      event->accept();
      return;
    }
    QWidget::mouseReleaseEvent(event);
  }

private:
  QToolBar *hud_ = nullptr;
  QString settingsKey_;
  QPoint dragStartGlobal_;
  QPoint dragStartPosition_;
  bool dragging_ = false;
};

class CompositionOverlayWidget final : public QWidget {
public:
  explicit CompositionOverlayWidget(CompositionViewport *viewport,
                                    QWidget *parent = nullptr)
      : QWidget(parent), viewport_(viewport) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_TranslucentBackground);
    setAutoFillBackground(false);

    navigationLabel_ = new QLabel(this);
    navigationLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
    navigationLabel_->setAlignment(Qt::AlignCenter);
    navigationLabel_->setContentsMargins(14, 4, 14, 4);
    navigationLabel_->setAutoFillBackground(true);
    QPalette navigationPalette = navigationLabel_->palette();
    navigationPalette.setColor(QPalette::Window, QColor(12, 16, 22, 220));
    navigationPalette.setColor(QPalette::WindowText,
                               QColor(226, 241, 252, 236));
    navigationLabel_->setPalette(navigationPalette);
    QFont navigationFont = navigationLabel_->font();
    navigationFont.setBold(true);
    navigationLabel_->setFont(navigationFont);
    navigationLabel_->hide();

    previewLabel_ = new QLabel(this);
    previewLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
    previewLabel_->setAlignment(Qt::AlignCenter);
    previewLabel_->setContentsMargins(12, 4, 12, 4);
    previewLabel_->setAutoFillBackground(true);
    QPalette previewPalette = previewLabel_->palette();
    previewPalette.setColor(QPalette::Window, QColor(56, 34, 12, 214));
    previewPalette.setColor(QPalette::WindowText, QColor(255, 229, 197, 240));
    previewLabel_->setPalette(previewPalette);
    QFont previewFont = previewLabel_->font();
    previewFont.setBold(true);
    previewLabel_->setFont(previewFont);
    previewLabel_->hide();

    resizeFrameTimer_ = new QTimer(this);
    resizeFrameTimer_->setInterval(90);
    QObject::connect(resizeFrameTimer_, &QTimer::timeout, this, [this]() {
      resizeFramePhase_ = (resizeFramePhase_ + 1) % 8;
      update();
    });
  }

  void syncToViewport() {
    if (!viewport_) {
      hide();
      return;
    }
    setGeometry(viewport_->geometry());
    raise();
    show();
    update();
  }

  void setActivePaneIndicatorProvider(
      std::function<std::optional<std::pair<QRect, QString>>()> provider) {
    activePaneIndicatorProvider_ = std::move(provider);
    update();
  }

  void setNavigationFeedbackProvider(std::function<QString()> provider) {
    navigationFeedbackProvider_ = std::move(provider);
    update();
  }

  void setPreviewBadgeProvider(std::function<QString()> provider) {
    previewBadgeProvider_ = std::move(provider);
    update();
  }

  void setResizeIndicatorProvider(std::function<bool()> provider) {
    resizeIndicatorProvider_ = std::move(provider);
    updateResizeIndicatorAnimation();
    update();
  }

protected:
  void paintEvent(QPaintEvent *) override {
    Q_UNUSED(viewport_);
    refreshNavigationFeedback();
    refreshPreviewBadge();
    updateResizeIndicatorAnimation();
    if (!activePaneIndicatorProvider_) {
      return;
    }
    const auto indicator = activePaneIndicatorProvider_();
    if (!indicator.has_value()) {
      return;
    }

    const QRect paneRect = indicator->first;
    const QString label = indicator->second;
    if (!paneRect.isValid()) {
      return;
    }

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRect frameRect = paneRect.adjusted(1, 1, -1, -1);
    QPen framePen(QColor(124, 214, 255, 245), 3.0);
    if (resizeIndicatorProvider_ && resizeIndicatorProvider_()) {
      framePen.setStyle(Qt::DashLine);
      framePen.setDashPattern({5.0, 3.0});
      framePen.setDashOffset(static_cast<qreal>(resizeFramePhase_) * -1.2);
    }
    p.setPen(framePen);
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(frameRect, 8.0, 8.0);

    if (!label.isEmpty()) {
      QFont font = p.font();
      font.setPointSizeF(std::max(8.5, font.pointSizeF() - 0.5));
      font.setBold(true);
      p.setFont(font);
      const QFontMetrics fm(font);
      const int chipW = std::max(84, fm.horizontalAdvance(label) + 24);
      const QRect chipRect(frameRect.left() + 10, frameRect.top() + 10, chipW, 24);
      p.setPen(Qt::NoPen);
      p.setBrush(QColor(14, 18, 26, 212));
      p.drawRoundedRect(chipRect, 12.0, 12.0);
      p.setPen(QColor(226, 241, 252, 236));
      p.drawText(chipRect, Qt::AlignCenter, label);
    }
  }

private:
  void updateResizeIndicatorAnimation() {
    const bool animate =
        resizeIndicatorProvider_ && resizeIndicatorProvider_();
    if (animate) {
      if (!resizeFrameTimer_->isActive()) {
        resizeFrameTimer_->start();
      }
      return;
    }
    if (resizeFrameTimer_->isActive()) {
      resizeFrameTimer_->stop();
    }
    resizeFramePhase_ = 0;
  }

  void refreshNavigationFeedback() {
    if (!navigationLabel_) {
      return;
    }
    const QString label =
        navigationFeedbackProvider_ ? navigationFeedbackProvider_() : QString{};
    if (label.isEmpty()) {
      navigationLabel_->hide();
      return;
    }
    navigationLabel_->setText(label);
    navigationLabel_->adjustSize();
    navigationLabel_->resize(std::max(76, navigationLabel_->width()), 28);
    navigationLabel_->move(
        std::max(12, (width() - navigationLabel_->width()) / 2),
        std::max(12, height() - navigationLabel_->height() - 18));
    navigationLabel_->show();
    navigationLabel_->raise();
  }

  void refreshPreviewBadge() {
    if (!previewLabel_) {
      return;
    }
    const QString label =
        previewBadgeProvider_ ? previewBadgeProvider_() : QString{};
    if (label.isEmpty()) {
      previewLabel_->hide();
      return;
    }
    previewLabel_->setText(label);
    previewLabel_->adjustSize();
    previewLabel_->resize(std::max(84, previewLabel_->width()), 28);
    previewLabel_->move(12, 12);
    previewLabel_->show();
    previewLabel_->raise();
  }

  CompositionViewport *viewport_ = nullptr;
  QLabel *navigationLabel_ = nullptr;
  QLabel *previewLabel_ = nullptr;
  QTimer *resizeFrameTimer_ = nullptr;
  int resizeFramePhase_ = 0;
  std::function<std::optional<std::pair<QRect, QString>>()> activePaneIndicatorProvider_;
  std::function<QString()> navigationFeedbackProvider_;
  std::function<QString()> previewBadgeProvider_;
  std::function<bool()> resizeIndicatorProvider_;
};

} // namespace

void openContentsViewerCompareSurface() {
  openContentsViewerCompareSurfaceImpl();
}

class ArtifactCompositionEditor::Impl {
public:
  enum class ImportPlacementSizeMode {
    Original = 0,
    Fit = 1,
    Fill = 2,
    Stretch = 3,
  };

  struct ImportPlacementSession {
    bool active = false;
    bool sizeAdjustSupported = true;
    ArtifactAbstractLayerPtr targetLayer;
    QString sourcePath;
    QString layerName;
    QSize sourceSize;
    QSize compositionSize;
    QPointF placementCenter;
    QRectF originalBounds;
    ImportPlacementSizeMode sizeMode = ImportPlacementSizeMode::Original;
    bool committed = false;
  };

  enum class ViewportLayoutMode {
    Single = 1,
    TwoUp = 2,
    FourUp = 4,
  };

  enum class WorkspaceMode {
    Design,
    Animate,
  };

  static constexpr int kViewportPaneCount = 4;

  struct PaneState {
    int paneId = 0;
    QRect rect;
    CompositionViewport *view = nullptr;
    CompositionRenderController *controller = nullptr;
    bool visible = false;
  };

  CompositionViewport *compositionView_ = nullptr;
  QWidget *viewportHost_ = nullptr;
  QWidget *viewportShell_ = nullptr;
  QHBoxLayout *viewportShellLayout_ = nullptr;
  QSplitter *viewportRowsSplitter_ = nullptr;
  QSplitter *viewportTopSplitter_ = nullptr;
  QSplitter *viewportBottomSplitter_ = nullptr;
  std::array<PaneState, kViewportPaneCount> panes_{{
      {0, QRect(), nullptr, nullptr, false},
      {1, QRect(), nullptr, nullptr, false},
      {2, QRect(), nullptr, nullptr, false},
      {3, QRect(), nullptr, nullptr, false},
  }};
  CompositionOverlayWidget *overlayView_ = nullptr;
  std::array<EmptyCompositionOverlayWidget *, kViewportPaneCount>
      emptyStateOverlays_{{nullptr, nullptr, nullptr, nullptr}};
  ViewOrientationWidget *viewOrientationWidget_ = nullptr;
  CompositionRenderController *renderController_ = nullptr;
  TextEditCaretOverlay *textEditOverlay_ = nullptr;
  ViewportLayoutButton *viewportLayoutButton_ = nullptr;
  ViewportLayoutButton *compositionCleanupButton_ = nullptr;
  ViewportLayoutButton *workspaceModeButton_ = nullptr;
  WorkspaceMode workspaceMode_ = WorkspaceMode::Animate;
  ViewportLayoutMode viewportLayoutMode_ = ViewportLayoutMode::Single;
  int activePaneId_ = 0;
  // Top Toolbar (Zoom/View controls)
  QToolBar *topToolbar_ = nullptr;
  QToolBar *toolHud_ = nullptr;
  QToolBar *zoomHud_ = nullptr;
  bool viewportToolboxesVisible_ = true;
  QFrame *chromeStrip_ = nullptr;
  QFrame *statusStrip_ = nullptr;
  bool presentationMode_ = false;
  CompositionChromeTabLabel *chromeTitleLabel_ = nullptr;
  QLabel *chromeDetailLabel_ = nullptr;
  QLabel *chromeMetaLabel_ = nullptr;
  QToolButton *breadcrumbButton_ = nullptr;
  QMenu *breadcrumbMenu_ = nullptr;
  ArtifactCore::CompositionID breadcrumbCompositionId_;
  QLabel *viewerTimecodeLabel_ = nullptr;
  QLabel *statusResolutionLabel_ = nullptr;
  QLabel *statusFrameRateLabel_ = nullptr;
  QToolButton *zoomControlButton_ = nullptr;
  QToolButton *fitControlButton_ = nullptr;
  QToolButton *arrangeHudButton_ = nullptr;
  QToolButton *cameraControlButton_ = nullptr;
  ViewportLayoutButton *previousFrameButton_ = nullptr;
  ViewportLayoutButton *playPauseButton_ = nullptr;
  ViewportLayoutButton *nextFrameButton_ = nullptr;
  QAction *resetAction_ = nullptr;
  QAction *zoomInAction_ = nullptr;
  QAction *zoomOutAction_ = nullptr;
  QAction *zoomFitAction_ = nullptr;
  QAction *zoom100Action_ = nullptr;
  QAction *editTextAction_ = nullptr;
  QToolButton *screenshotButton_ = nullptr;
  QToolButton *viewportRenderOutputButton_ = nullptr;
  QAction *quickScreenshotAction_ = nullptr;
  QAction *advancedScreenshotAction_ = nullptr;
  QAction *viewportRenderOutputAction_ = nullptr;
  QAction *compareAction_ = nullptr;
  QAction *motionPathAction_ = nullptr;
  QAction *effectHitboxAction_ = nullptr;
  QAction *layerChromeAction_ = nullptr;
  QAction *lockViewAction_ = nullptr;
  QAction *autoFourUpAction_ = nullptr;
  QAction *densityHeatmapAction_ = nullptr;
  QAction *gizmoVisibleAction_ = nullptr;
  QAction *xRayAction_ = nullptr;
  QSlider *xRayOpacitySlider_ = nullptr;
  QAction *isolationAction_ = nullptr;
  QToolButton *shadingButton_ = nullptr;
  QToolButton *viewPresetButton_ = nullptr;
  QToolButton *viewportBookmarkButton_ = nullptr;
  QAction *renderSuspendAction_ = nullptr;
  QAction *previewOrbitAction_ = nullptr;
  QAction *vectorScopeAction_ = nullptr;
  QPointer<QDialog> vectorScopeDialog_;
  QToolButton *toolModeButton_ = nullptr;
  QFrame *trackerPanel_ = nullptr;
  QLabel *trackerPanelModeLabel_ = nullptr;
  QLabel *trackerSessionNamePanelLabel_ = nullptr;
  QLabel *trackerPanelSourceLabel_ = nullptr;
  QLabel *trackerPanelQualityLabel_ = nullptr;
  QLabel *trackerPanelProblemsLabel_ = nullptr;
  QLabel *trackerPanelFrameReviewLabel_ = nullptr;
  TrackerConfidenceChart *trackerPanelConfidenceChart_ = nullptr;
  QLabel *trackerPanelFramesLabel_ = nullptr;
  QLabel *trackerPanelStatusLabel_ = nullptr;
  QLabel *trackerPanelTargetLabel_ = nullptr;
  QLabel *trackerMaskPathPanelLabel_ = nullptr;
  QLabel *trackerConfidenceThresholdPanelLabel_ = nullptr;
  QLabel *trackerPointCountPanelLabel_ = nullptr;
  QWidget *trackerPointControlsPanel_ = nullptr;
  QProgressBar *trackerPanelProgress_ = nullptr;
  ViewportLayoutButton *trackerPointModePanelButton_ = nullptr;
  ViewportLayoutButton *trackerPlanarModePanelButton_ = nullptr;
  ViewportLayoutButton *trackerCreatePanelButton_ = nullptr;
  ViewportLayoutButton *trackerDeletePanelButton_ = nullptr;
  ViewportLayoutButton *trackerSessionPreviousPanelButton_ = nullptr;
  ViewportLayoutButton *trackerSessionNextPanelButton_ = nullptr;
  ViewportLayoutButton *trackerSourcePreviousPanelButton_ = nullptr;
  ViewportLayoutButton *trackerSourceNextPanelButton_ = nullptr;
  ViewportLayoutButton *trackerSourceUseSelectionPanelButton_ = nullptr;
  ViewportLayoutButton *trackerGeometryPanelButton_ = nullptr;
  ViewportLayoutButton *trackerResetPanelButton_ = nullptr;
  ViewportLayoutButton *trackerAddPointPanelButton_ = nullptr;
  ViewportLayoutButton *trackerRemovePointPanelButton_ = nullptr;
  ViewportLayoutButton *trackerMethodPanelButton_ = nullptr;
  ViewportLayoutButton *trackerConfidenceDownPanelButton_ = nullptr;
  ViewportLayoutButton *trackerConfidenceUpPanelButton_ = nullptr;
  ViewportLayoutButton *trackerApplyPositionPanelButton_ = nullptr;
  ViewportLayoutButton *trackerApplyAnchorPanelButton_ = nullptr;
  ViewportLayoutButton *trackerApplyAllPanelButton_ = nullptr;
  ViewportLayoutButton *trackerApplyCornerPinPanelButton_ = nullptr;
  ViewportLayoutButton *trackerApplyMaskPanelButton_ = nullptr;
  ViewportLayoutButton *trackerMaskPathPreviousPanelButton_ = nullptr;
  ViewportLayoutButton *trackerMaskPathNextPanelButton_ = nullptr;
  ViewportLayoutButton *trackerTrackBackwardPanelButton_ = nullptr;
  ViewportLayoutButton *trackerStepBackwardPanelButton_ = nullptr;
  ViewportLayoutButton *trackerStopPanelButton_ = nullptr;
  ViewportLayoutButton *trackerTrackForwardPanelButton_ = nullptr;
  ViewportLayoutButton *trackerStepForwardPanelButton_ = nullptr;
  ViewportLayoutButton *trackerTrackAllPanelButton_ = nullptr;
  ViewportLayoutButton *trackerReviewProblemsPanelButton_ = nullptr;
  ViewportLayoutButton *trackerReviewPreviousProblemPanelButton_ = nullptr;
  ViewportLayoutButton *trackerSmoothPanelButton_ = nullptr;
  ViewportLayoutButton *trackerRemoveOutliersPanelButton_ = nullptr;
  ViewportLayoutButton *trackerFilterConfidencePanelButton_ = nullptr;
  QToolButton *gizmoModeButton_ = nullptr;
  QToolButton *pivotModeButton_ = nullptr;
  QAction *immersiveAction_ = nullptr;
  bool immersiveMode_ = false;
  QShortcut* immersiveExitShortcut_ = nullptr;
  QShortcut* placeWorkCursorShortcut_ = nullptr;
  QShortcut* centerWorkCursorShortcut_ = nullptr;
  QShortcut* clearWorkCursorShortcut_ = nullptr;
  QShortcut* viewUndoShortcut_ = nullptr;
  QShortcut* viewRedoShortcut_ = nullptr;
  std::size_t shortcutListenerToken_ = 0;
  struct PreviewOrbitSnapshot {
    QQuaternion orientation;
    QPointF pan;
    float zoom = 1.0f;
    CompositionViewport::NavigationSessionState navigation;
  };
  QHash<CompositionRenderController *, PreviewOrbitSnapshot>
      previewOrbitSnapshots_;
  bool previewOrbitMode_ = false;
  ViewportChannelDisplayMode viewportChannelDisplayMode_ =
      ViewportChannelDisplayMode::Color;
  DisplayMode lastToolServiceDisplayMode_ = DisplayMode::Color;
  std::optional<QQuaternion> pendingViewCubeOrientation_;
  bool viewCubeUpdateQueued_ = false;

  PaneState *pane(int paneId) {
    if (paneId < 0 || paneId >= kViewportPaneCount) {
      return nullptr;
    }
    return &panes_[paneId];
  }

  const PaneState *pane(int paneId) const {
    if (paneId < 0 || paneId >= kViewportPaneCount) {
      return nullptr;
    }
    return &panes_[paneId];
  }

  PaneState *activePane() { return pane(activePaneId_); }

  const PaneState *activePane() const { return pane(activePaneId_); }

  CompositionViewport *activeViewport() const {
    if (const auto *paneState = activePane()) {
      if (paneState->view) {
        return paneState->view;
      }
    }
    return compositionView_;
  }

  CompositionRenderController *activeRenderController() const {
    if (const auto *paneState = activePane()) {
      if (paneState->controller) {
        return paneState->controller;
      }
    }
    return renderController_;
  }

  void setActivePane(ArtifactCompositionEditor *owner, int paneId) {
    const int paneCount = activeViewportPaneCount();
    const int clampedPaneId =
        std::clamp(paneId, 0, std::max(0, paneCount - 1));
    if (activePaneId_ == clampedPaneId) {
      return;
    }
    activePaneId_ = clampedPaneId;
    if (const auto *toolManager =
            ArtifactApplicationManager::instance()
                ? ArtifactApplicationManager::instance()->toolManager()
                : nullptr;
        toolManager && (toolManager->activeTool() == ToolType::Pen ||
                        toolManager->activeTool() == ToolType::Shape)) {
      forceFrontForPlanarEditingTool(toolManager->activeTool());
    }
    syncOverlayGeometry(owner);
    refreshTrackerPanel();
    if (overlayView_) {
      overlayView_->update();
    }
  }

  int activeViewportPaneCount() const {
    switch (viewportLayoutMode_) {
    case ViewportLayoutMode::Single:
      return 1;
    case ViewportLayoutMode::TwoUp:
      return 2;
    case ViewportLayoutMode::FourUp:
      return 4;
    }
    return 1;
  }

  QString viewportLayoutLabel() const {
    switch (viewportLayoutMode_) {
    case ViewportLayoutMode::Single:
      return QStringLiteral("1 View");
    case ViewportLayoutMode::TwoUp:
      return QStringLiteral("2-Up");
    case ViewportLayoutMode::FourUp:
      return QStringLiteral("4-Up");
    }
    return QStringLiteral("1 View");
  }

  QString activePaneViewLabel() const {
    auto *controller = activeRenderController();
    const int paneCount = activeViewportPaneCount();
    const int paneIndex = std::clamp(activePaneId_ + 1, 1, std::max(1, paneCount));
    const QString panePrefix = paneCount > 1
                                   ? QStringLiteral("Pane %1/%2 · ")
                                         .arg(paneIndex)
                                         .arg(paneCount)
                                   : QString{};
    if (!controller) {
      return panePrefix.isEmpty() ? QStringLiteral("Active View")
                                  : QStringLiteral("%1Active View").arg(panePrefix);
    }
    const auto makeLabel = [&panePrefix](const QString &label) {
      return panePrefix.isEmpty() ? label : QStringLiteral("%1%2").arg(panePrefix, label);
    };
    switch (controller->viewportOrientation()) {
    case ArtifactCore::ViewOrientationHotspot::Top:
      return makeLabel(QStringLiteral("Active: Top"));
    case ArtifactCore::ViewOrientationHotspot::Bottom:
      return makeLabel(QStringLiteral("Active: Bottom"));
    case ArtifactCore::ViewOrientationHotspot::Left:
      return makeLabel(QStringLiteral("Active: Left"));
    case ArtifactCore::ViewOrientationHotspot::Right:
      return makeLabel(QStringLiteral("Active: Right"));
    case ArtifactCore::ViewOrientationHotspot::Back:
      return makeLabel(QStringLiteral("Active: Back"));
    case ArtifactCore::ViewOrientationHotspot::Front:
      return makeLabel(QStringLiteral("Active: Front"));
    case ArtifactCore::ViewOrientationHotspot::FrontTop:
      return makeLabel(QStringLiteral("Active: Front Top"));
    case ArtifactCore::ViewOrientationHotspot::FrontBottom:
      return makeLabel(QStringLiteral("Active: Front Bottom"));
    case ArtifactCore::ViewOrientationHotspot::FrontLeft:
      return makeLabel(QStringLiteral("Active: Front Left"));
    case ArtifactCore::ViewOrientationHotspot::FrontRight:
      return makeLabel(QStringLiteral("Active: Front Right"));
    case ArtifactCore::ViewOrientationHotspot::BackTop:
      return makeLabel(QStringLiteral("Active: Back Top"));
    case ArtifactCore::ViewOrientationHotspot::BackBottom:
      return makeLabel(QStringLiteral("Active: Back Bottom"));
    case ArtifactCore::ViewOrientationHotspot::BackLeft:
      return makeLabel(QStringLiteral("Active: Back Left"));
    case ArtifactCore::ViewOrientationHotspot::BackRight:
      return makeLabel(QStringLiteral("Active: Back Right"));
    case ArtifactCore::ViewOrientationHotspot::LeftTop:
      return makeLabel(QStringLiteral("Active: Left Top"));
    case ArtifactCore::ViewOrientationHotspot::LeftBottom:
      return makeLabel(QStringLiteral("Active: Left Bottom"));
    case ArtifactCore::ViewOrientationHotspot::RightTop:
      return makeLabel(QStringLiteral("Active: Right Top"));
    case ArtifactCore::ViewOrientationHotspot::RightBottom:
      return makeLabel(QStringLiteral("Active: Right Bottom"));
    case ArtifactCore::ViewOrientationHotspot::FrontTopLeft:
      return makeLabel(QStringLiteral("Active: Front Top Left"));
    case ArtifactCore::ViewOrientationHotspot::FrontTopRight:
      return makeLabel(QStringLiteral("Active: Front Top Right"));
    case ArtifactCore::ViewOrientationHotspot::FrontBottomLeft:
      return makeLabel(QStringLiteral("Active: Front Bottom Left"));
    case ArtifactCore::ViewOrientationHotspot::FrontBottomRight:
      return makeLabel(QStringLiteral("Active: Front Bottom Right"));
    case ArtifactCore::ViewOrientationHotspot::BackTopLeft:
      return makeLabel(QStringLiteral("Active: Back Top Left"));
    case ArtifactCore::ViewOrientationHotspot::BackTopRight:
      return makeLabel(QStringLiteral("Active: Back Top Right"));
    case ArtifactCore::ViewOrientationHotspot::BackBottomLeft:
      return makeLabel(QStringLiteral("Active: Back Bottom Left"));
    case ArtifactCore::ViewOrientationHotspot::BackBottomRight:
      return makeLabel(QStringLiteral("Active: Back Bottom Right"));
    case ArtifactCore::ViewOrientationHotspot::None:
      return makeLabel(QStringLiteral("Active: Perspective"));
    }
    return makeLabel(QStringLiteral("Active View"));
  }

  bool activePaneResizePending() const {
    const auto *paneState = activePane();
    return paneState && paneState->view && paneState->view->isResizePending();
  }

  std::optional<std::pair<QRect, QString>> activePaneIndicator() const {
    if (activeViewportPaneCount() <= 1) {
      return std::nullopt;
    }
    const auto *paneState = activePane();
    if (!paneState || !paneState->view || !paneState->view->isVisible()) {
      return std::nullopt;
    }
    return std::make_pair(QRect(QPoint(0, 0), paneState->view->size()),
                          activePaneViewLabel());
  }

  QString activeNavigationFeedbackLabel() const {
    if (const auto *viewport = activeViewport()) {
      return viewport->navigationFeedbackLabel();
    }
    return {};
  }

  ViewportLayoutMode nextViewportLayoutMode() const {
    switch (viewportLayoutMode_) {
    case ViewportLayoutMode::Single:
      return ViewportLayoutMode::TwoUp;
    case ViewportLayoutMode::TwoUp:
      return ViewportLayoutMode::FourUp;
    case ViewportLayoutMode::FourUp:
      return ViewportLayoutMode::Single;
    }
    return ViewportLayoutMode::Single;
  }

  void forEachRenderController(const std::function<void(CompositionRenderController *)> &fn) {
    for (const auto &paneState : panes_) {
      if (paneState.controller) {
        fn(paneState.controller);
      }
    }
  }

  void forEachActiveSecondaryController(
      const std::function<void(CompositionRenderController *)> &fn) {
    for (int i = 1; i < activeViewportPaneCount(); ++i) {
      if (const auto *paneState = pane(i); paneState && paneState->controller) {
        fn(paneState->controller);
      }
    }
  }

  void forEachSecondaryController(
      const std::function<void(CompositionRenderController *)> &fn) {
    for (int i = 1; i < kViewportPaneCount; ++i) {
      if (const auto *paneState = pane(i); paneState && paneState->controller) {
        fn(paneState->controller);
      }
    }
  }

  void forEachActiveViewport(const std::function<void(CompositionViewport *, int)> &fn) {
    const int paneCount = activeViewportPaneCount();
    for (int i = 0; i < paneCount; ++i) {
      if (const auto *paneState = pane(i); paneState && paneState->view) {
        fn(paneState->view, i);
      }
    }
  }

  std::array<QRect, kViewportPaneCount> computePaneRects(const QRect &hostRect) const {
    std::array<QRect, kViewportPaneCount> rects{};
    if (!hostRect.isValid()) {
      return rects;
    }

    switch (viewportLayoutMode_) {
    case ViewportLayoutMode::Single:
      rects[0] = hostRect;
      break;
    case ViewportLayoutMode::TwoUp: {
      const int leftWidth = hostRect.width() / 2;
      rects[0] = QRect(hostRect.left(), hostRect.top(), leftWidth, hostRect.height());
      rects[1] = QRect(hostRect.left() + leftWidth, hostRect.top(),
                       hostRect.width() - leftWidth, hostRect.height());
      break;
    }
    case ViewportLayoutMode::FourUp: {
      const int topHeight = hostRect.height() / 2;
      const int leftWidth = hostRect.width() / 2;
      rects[0] = QRect(hostRect.left(), hostRect.top(), leftWidth, topHeight);
      rects[1] = QRect(hostRect.left() + leftWidth, hostRect.top(),
                       hostRect.width() - leftWidth, topHeight);
      rects[2] = QRect(hostRect.left(), hostRect.top() + topHeight,
                       leftWidth, hostRect.height() - topHeight);
      rects[3] = QRect(hostRect.left() + leftWidth, hostRect.top() + topHeight,
                       hostRect.width() - leftWidth, hostRect.height() - topHeight);
      break;
    }
    }

    return rects;
  }

  void applyViewportLayout() {
    const int paneCount = activeViewportPaneCount();
    for (int i = 0; i < kViewportPaneCount; ++i) {
      if (auto *paneState = pane(i)) {
        paneState->visible = i < paneCount;
        if (paneState->view) {
          paneState->view->setVisible(paneState->visible);
        }
      }
    }
    if (viewportHost_) {
      const auto rects = computePaneRects(viewportHost_->rect());
      for (int i = 0; i < kViewportPaneCount; ++i) {
        if (auto *paneState = pane(i)) {
          paneState->rect = rects[i];
        }
      }
    }
    activePaneId_ = std::clamp(activePaneId_, 0, std::max(0, paneCount - 1));
    if (viewportLayoutButton_) {
      viewportLayoutButton_->setText(viewportLayoutLabel());
      updateAccessibleState(
          viewportLayoutButton_, QStringLiteral("Current layout: %1. Cycle between one, two, and four views.")
                                     .arg(viewportLayoutLabel()));
    }
    if (viewportTopSplitter_) {
      if (paneCount <= 1) {
        viewportTopSplitter_->setSizes({1, 0});
      } else {
        const int paneWidth = std::max(1, viewportTopSplitter_->width() / 2);
        viewportTopSplitter_->setSizes({paneWidth, paneWidth});
      }
    }
    if (viewportBottomSplitter_) {
      const bool showBottomRow = paneCount >= 4;
      viewportBottomSplitter_->setVisible(showBottomRow);
      if (showBottomRow) {
        const int paneWidth = std::max(1, viewportBottomSplitter_->width() / 2);
        viewportBottomSplitter_->setSizes({paneWidth, paneWidth});
      }
    }
    if (viewportRowsSplitter_) {
      if (paneCount >= 4) {
        const int paneHeight = std::max(1, viewportRowsSplitter_->height() / 2);
        viewportRowsSplitter_->setSizes({paneHeight, paneHeight});
      } else {
        viewportRowsSplitter_->setSizes({1, 0});
      }
    }
  }

  // Bottom Viewer Controls
  QWidget *bottomBar_ = nullptr;
  QComboBox *resolutionCombo_ = nullptr;
  QLabel *refiningStatusLabel_ = nullptr;
  QTimer *refiningStatusTimer_ = nullptr;
  QString refiningStatusCache_;
  QToolButton *fastPreviewBtn_ = nullptr;
  QToolButton *hdrDisplayBtn_ = nullptr;
  QToolButton *displayOptionsBtn_ = nullptr;
  bool compactViewportControls_ = false;
  bool layerChromeVisible_ = true;
  bool lockViewToSelection_ = false;
  bool autoAssignFourUpViews_ = true;
  bool screenshotExportInProgress_ = false;
  quint64 viewportLayoutGeneration_ = 0;

  void refreshHDRDisplayState() {
    if (!hdrDisplayBtn_) {
      return;
    }
    const bool hdr = Artifact::RenderConfig::hdrDisplayEnabled();
    hdrDisplayBtn_->setText(hdr ? QStringLiteral("HDR")
                               : QStringLiteral("SDR"));
    hdrDisplayBtn_->setToolTip(
        hdr ? QStringLiteral("HDR display (scRGB)")
            : QStringLiteral("SDR display (sRGB)"));
  }

  bool selectionSyncQueued_ = false;
  bool toolLabelSyncQueued_ = false;
  bool dirtyStateSyncQueued_ = false;
  std::chrono::steady_clock::time_point lastMaskShortcutPressTime_{};
  bool lastMaskShortcutPressValid_ = false;
  ArtifactCore::EventBus eventBus_ = ArtifactCore::globalEventBus();
  std::vector<ArtifactCore::EventBus::Subscription> eventBusSubscriptions_;
  ProfilerOverlayWidget *profilerOverlay_ = nullptr;
  ProfilerPanelWidget *profilerPanel_ = nullptr;
  EventBusDebuggerWidget *eventBusDebugger_ = nullptr;
  int startupCompositionRetryCount_ = 0;
  ImportPlacementSession importPlacementSession_;

  // 外部 signal から即時に widget を書き換えず、イベントループの次 tick
  // にまとめて反映する。
  void queueSelectionSync(ArtifactCompositionEditor *owner) {
    if (!owner || selectionSyncQueued_) {
      return;
    }
    selectionSyncQueued_ = true;
    QCoreApplication::postEvent(
        owner, new CompositionEditorDeferredEvent(
                   CompositionEditorDeferredEvent::Kind::SelectionSync));
  }

  void queueToolLabelSync(ArtifactCompositionEditor *owner) {
    if (!owner || toolLabelSyncQueued_) {
      return;
    }
    toolLabelSyncQueued_ = true;
    QCoreApplication::postEvent(
        owner, new CompositionEditorDeferredEvent(
                   CompositionEditorDeferredEvent::Kind::ToolLabelSync));
  }

  void queueDirtyStateSync(ArtifactCompositionEditor *owner) {
    if (!owner || dirtyStateSyncQueued_) {
      return;
    }
    dirtyStateSyncQueued_ = true;
    QCoreApplication::postEvent(
        owner, new CompositionEditorDeferredEvent(
                   CompositionEditorDeferredEvent::Kind::DirtyStateSync));
  }

  void activateMaskEditingTool() {
    if (auto *toolManager =
            ArtifactApplicationManager::instance()
                ? ArtifactApplicationManager::instance()->toolManager()
                : nullptr) {
      toolManager->setActiveTool(ToolType::Pen);
    }
  }

  bool isMaskNavigationLocked() const {
    const auto *app = ArtifactApplicationManager::instance();
    const auto *toolManager = app ? app->toolManager() : nullptr;
    if (toolManager && toolManager->activeTool() == ToolType::Pen) {
      return true;
    }
    const auto *controller = activeRenderController();
    return controller && controller->hasPendingMaskEdit();
  }

  // Pushes the controller's live orientation into the view cube. Call this
  // after any path that writes the orientation without routing through the
  // widget (view undo/redo, bookmark restore, template restore), otherwise
  // the cube keeps showing the previous direction.
  void syncViewCubeOrientation() {
    auto *controller = activeRenderController();
    if (!controller) {
      return;
    }
    if (viewOrientationWidget_) {
      viewOrientationWidget_->setOrientationQuaternion(
          controller->viewportOrientationQuaternion());
    }
    if (overlayView_) {
      overlayView_->update();
    }
  }

  void forceFrontForPlanarEditingTool(ToolType toolType) {
    if (toolType != ToolType::Pen && toolType != ToolType::Shape) {
      return;
    }
    auto *controller = activeRenderController();
    if (!controller) {
      return;
    }
    controller->setViewportOrientation(
        ArtifactCore::ViewOrientationHotspot::Front);
    if (viewOrientationWidget_) {
      viewOrientationWidget_->setOrientationQuaternion(
          controller->viewportOrientationQuaternion());
    }
    if (overlayView_) {
      overlayView_->update();
    }
  }

  bool isMaskEditingToolActive() const {
    auto *toolManager =
        ArtifactApplicationManager::instance()
            ? ArtifactApplicationManager::instance()->toolManager()
            : nullptr;
    return toolManager && toolManager->activeTool() == ToolType::Pen;
  }

  void showMaskEditingGuides() {
    if (!renderController_) {
      return;
    }
    renderController_->setLineDebugKindVisible(LineDebugKind::MaskPath, true);
    renderController_->setLineDebugKindVisible(LineDebugKind::MaskHandle, true);
  }

  QVector<ArtifactCore::CompositionID> compositionBreadcrumb(
      const ArtifactCore::CompositionID &currentId) const {
    QVector<ArtifactCore::CompositionID> chain;
    auto *svc = ArtifactProjectService::instance();
    if (!svc || currentId.isNil()) return chain;
    chain.push_back(currentId);
    QSet<QString> visited;
    visited.insert(currentId.toString());
    for (int depth = 0; depth < 32; ++depth) {
      const auto childId = chain.front();
      ArtifactCore::CompositionID parentId;
      const auto items = svc->projectItems();
      std::function<void(ProjectItem *)> visit = [&](ProjectItem *item) {
        if (!item || !parentId.isNil()) return;
        if (item->type() == eProjectItemType::Composition) {
          auto *compItem = static_cast<CompositionItem *>(item);
          const auto parent = svc->findComposition(compItem->compositionId).ptr.lock();
          if (parent) {
            for (const auto &layer : parent->allLayerRef()) {
              const auto precomp =
                  ArtifactCore::dynamicPointerCast<ArtifactCompositionLayer>(layer);
              if (precomp && precomp->sourceCompositionId() == childId) {
                parentId = compItem->compositionId;
                return;
              }
            }
          }
        }
        for (ProjectItem *child : item->children) visit(child);
      };
      for (ProjectItem *item : items) visit(item);
      if (parentId.isNil() || visited.contains(parentId.toString())) break;
      visited.insert(parentId.toString());
      chain.prepend(parentId);
    }
    return chain;
  }

  void syncBreadcrumb(const ArtifactCompositionPtr &comp) {
    if (!breadcrumbButton_ || !breadcrumbMenu_) return;
    const auto currentId = comp ? comp->id() : ArtifactCore::CompositionID{};
    if (currentId == breadcrumbCompositionId_) return;
    breadcrumbCompositionId_ = currentId;
    breadcrumbMenu_->clear();
    const auto chain = compositionBreadcrumb(currentId);
    if (chain.isEmpty()) {
      breadcrumbButton_->setText(QStringLiteral("Navigate"));
      breadcrumbButton_->setEnabled(false);
      return;
    }
    QStringList labels;
    QVector<ArtifactCore::CompositionID> displayChain;
    auto *svc = ArtifactProjectService::instance();
    for (const auto &id : chain) {
      const auto item = svc ? svc->findComposition(id).ptr.lock()
                            : ArtifactCompositionPtr{};
      if (!item) {
        continue;
      }
      const QString label = item->settings().compositionName().toQString().trimmed();
      if (label.isEmpty()) {
        continue;
      }
      displayChain.push_back(id);
      labels.push_back(label);
    }
    if (labels.isEmpty()) {
      breadcrumbButton_->setText(QStringLiteral("Navigate"));
      breadcrumbButton_->setEnabled(false);
      return;
    }
    breadcrumbButton_->setText(labels.join(QStringLiteral(" > ")));
    breadcrumbButton_->setEnabled(displayChain.size() > 1);
    for (int i = 0; i < displayChain.size(); ++i) {
      QAction *action = breadcrumbMenu_->addAction(labels.at(i));
      action->setEnabled(i != displayChain.size() - 1);
      const auto id = displayChain.at(i);
      QObject::connect(action, &QAction::triggered, breadcrumbMenu_, [this, id]() {
        if (auto *svc = ArtifactProjectService::instance()) {
          const auto result = svc->changeCurrentComposition(id);
          if (result.success) syncChromeSummary(nullptr);
        }
      });
    }
  }

  void syncChromeSummary(ArtifactCompositionEditor *owner) {
    Q_UNUSED(owner);
    if (!chromeStrip_ || !chromeTitleLabel_ || !chromeDetailLabel_ ||
        !chromeMetaLabel_) {
      return;
    }

    const auto comp = renderController_ ? renderController_->composition()
                                        : ArtifactCompositionPtr{};
    auto *selection = ArtifactLayerSelectionManager::instance();
    const auto current =
        selection ? selection->currentLayer() : ArtifactAbstractLayerPtr{};
    const QString compName =
        comp ? comp->settings().compositionName().toQString()
             : QStringLiteral("<no composition>");
    syncBreadcrumb(comp);
    const QString layerName = current
                                  ? (current->layerName().trimmed().isEmpty()
                                         ? current->id().toString()
                                         : current->layerName().trimmed())
                                  : QStringLiteral("<none>");
    chromeTitleLabel_->setText(comp ? compName : QStringLiteral("Composition"));
    bool projectDirty = false;
    if (auto *service = ArtifactProjectService::instance();
        service && service->hasProject()) {
      const auto project = service->getCurrentProjectSharedPtr();
      projectDirty = project && project->isDirty();
    }
    if (!projectDirty) {
      if (auto *undoManager = UndoManager::instance()) {
        projectDirty = undoManager->hasUnsavedChanges();
      }
    }
    if (chromeTitleLabel_->property("artifactDocumentDirty").toBool() !=
        projectDirty) {
      chromeTitleLabel_->setProperty("artifactDocumentDirty", projectDirty);
      chromeTitleLabel_->update();
    }
    chromeDetailLabel_->setText(
        current ? QStringLiteral("Layer Solo  ·  %1").arg(layerName)
                : QStringLiteral("Layer Solo"));
    chromeDetailLabel_->setEnabled(static_cast<bool>(current));
    chromeMetaLabel_->hide();

    const qint64 frame = comp ? comp->framePosition().framePosition() : 0;
    const double fps = safeCompositionFrameRate(comp.get());
    syncViewerFrame(frame);
    syncPlaybackButtonState();
    if (statusResolutionLabel_) {
      const QSize size = comp ? comp->settings().compositionSize() : QSize();
      statusResolutionLabel_->setText(
          size.isValid() ? QStringLiteral("%1 × %2").arg(size.width()).arg(size.height())
                         : QStringLiteral("— × —"));
      updateAccessibleState(
          statusResolutionLabel_,
          QStringLiteral("Composition resolution: %1")
              .arg(statusResolutionLabel_->text()));
    }
    if (statusFrameRateLabel_) {
      statusFrameRateLabel_->setText(
          comp ? QStringLiteral("%1 fps").arg(fps, 0, 'f',
                                               std::abs(fps - std::round(fps)) < 0.001 ? 0 : 2)
               : QStringLiteral("— fps"));
      updateAccessibleState(
          statusFrameRateLabel_,
          QStringLiteral("Composition frame rate: %1")
              .arg(statusFrameRateLabel_->text()));
    }
  }

  void showDocumentTabMenu(ArtifactCompositionEditor *owner,
                           const QPoint &globalPosition) {
    if (!owner) {
      return;
    }
    QMenu menu(chromeTitleLabel_);
    polishEditorMenu(&menu, owner);
    const bool dirty = chromeTitleLabel_ &&
                       chromeTitleLabel_->property("artifactDocumentDirty").toBool();
    QAction *saveProject = menu.addAction(QStringLiteral("プロジェクトを保存"));
    saveProject->setEnabled(dirty);
    QAction *saveAsProject = menu.addAction(QStringLiteral("名前を付けて保存..."));
    menu.addSeparator();
    QAction *closeView = menu.addAction(
        QStringLiteral("コンポジション表示を閉じる（プロジェクトは保持）"));

    QAction *selected = menu.exec(globalPosition);
    if (selected == saveProject) {
      if (QAction *action = findApplicationAction(
              QKeySequence(Qt::CTRL | Qt::Key_S))) {
        action->trigger();
      }
    } else if (selected == saveAsProject) {
      if (QAction *action = findApplicationAction(
              QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S))) {
        action->trigger();
      }
    } else if (selected == closeView) {
      owner->setComposition(nullptr);
    }
  }

  void syncRefiningStatusLabel() {
    if (!refiningStatusLabel_) {
      return;
    }
    auto *controller = activeRenderController();
    QString text;
    if (controller) {
      controller->expireRefiningFlashIfNeeded();
      switch (controller->refiningState()) {
        case CompositionRefiningState::Refining: {
          const int percent = controller->refiningProgressPercent();
          text = percent >= 0
              ? QStringLiteral("Refining… %1%").arg(percent)
              : QStringLiteral("Refining…");
          break;
        }
        case CompositionRefiningState::Completed: {
          const double seconds =
              static_cast<double>(controller->refiningDurationMs()) / 1000.0;
          text = QStringLiteral("Full quality · %1 s").arg(seconds, 0, 'f', 1);
          break;
        }
        case CompositionRefiningState::Idle:
          break;
      }
    }
    if (text != refiningStatusCache_) {
      refiningStatusCache_ = text;
      refiningStatusLabel_->setText(text);
      refiningStatusLabel_->setVisible(!text.isEmpty());
    }
  }

  void syncViewerFrame(const qint64 frame) {
    const auto comp = renderController_ ? renderController_->composition()
                                        : ArtifactCompositionPtr{};
    const double fps = safeCompositionFrameRate(comp.get());
    const qint64 fpsBase = std::max<qint64>(1, std::llround(fps));
    const qint64 safeFrame = std::max<qint64>(0, frame);
    const qint64 totalSeconds = safeFrame / fpsBase;
    const qint64 framePart = safeFrame % fpsBase;
    if (viewerTimecodeLabel_) {
      viewerTimecodeLabel_->setText(
          QStringLiteral("%1:%2:%3:%4")
              .arg(totalSeconds / 3600, 2, 10, QLatin1Char('0'))
              .arg((totalSeconds / 60) % 60, 2, 10, QLatin1Char('0'))
              .arg(totalSeconds % 60, 2, 10, QLatin1Char('0'))
              .arg(framePart, 2, 10, QLatin1Char('0')));
    }
  }

  void syncPlaybackButtonState() {
    if (!playPauseButton_) return;
    const bool playing = ArtifactPlaybackService::instance() &&
                         ArtifactPlaybackService::instance()->isPlaying();
    const QString accessibleAction = playing ? QStringLiteral("Pause")
                                             : QStringLiteral("Play");
    playPauseButton_->setIcon(loadIconWithFallback(
        playing ? QStringLiteral("Studio/playback_pause.svg")
                : QStringLiteral("Studio/playback_play.svg")));
    playPauseButton_->setToolTip(accessibleAction);
    playPauseButton_->setAccessibleName(accessibleAction);
    updateAccessibleState(
        playPauseButton_, playing
                              ? QStringLiteral("Playback is running. Activate to pause.")
                              : QStringLiteral("Playback is stopped. Activate to play."));
  }

  void openCreateCompositionDialog(ArtifactCompositionEditor *owner) {
    QWidget *dialogParent = owner ? owner->window() : nullptr;
    CreateCompositionDialog dialog(dialogParent);
    if (dialog.exec() == QDialog::Accepted) {
      const ArtifactCompositionInitParams params = dialog.acceptedInitParams();
      QTimer::singleShot(0, dialogParent ? dialogParent : owner, [params]() {
        if (auto *service = ArtifactProjectService::instance()) {
          service->createComposition(params);
        }
      });
    }
  }

  QString importPlacementModeLabel() const {
    switch (importPlacementSession_.sizeMode) {
    case ImportPlacementSizeMode::Original:
      return QStringLiteral("Original");
    case ImportPlacementSizeMode::Fit:
      return QStringLiteral("Fit");
    case ImportPlacementSizeMode::Fill:
      return QStringLiteral("Fill");
    case ImportPlacementSizeMode::Stretch:
      return QStringLiteral("Stretch");
    }
    return QStringLiteral("Original");
  }

  QRectF importPlacementBounds(ImportPlacementSizeMode mode) const {
    if (!importPlacementSession_.sizeAdjustSupported) {
      return QRectF();
    }
    if (!importPlacementSession_.compositionSize.isValid() ||
        !importPlacementSession_.sourceSize.isValid() ||
        importPlacementSession_.sourceSize.width() <= 0 ||
        importPlacementSession_.sourceSize.height() <= 0) {
      return QRectF();
    }
    const double compW = std::max<double>(1.0, static_cast<double>(importPlacementSession_.compositionSize.width()));
    const double compH = std::max<double>(1.0, static_cast<double>(importPlacementSession_.compositionSize.height()));
    const double srcW = std::max<double>(1.0, static_cast<double>(importPlacementSession_.sourceSize.width()));
    const double srcH = std::max<double>(1.0, static_cast<double>(importPlacementSession_.sourceSize.height()));
    double w = srcW;
    double h = srcH;
    switch (mode) {
    case ImportPlacementSizeMode::Original:
      break;
    case ImportPlacementSizeMode::Fit: {
      const double scale = std::min(compW / srcW, compH / srcH);
      w = srcW * scale;
      h = srcH * scale;
      break;
    }
    case ImportPlacementSizeMode::Fill: {
      const double scale = std::max<double>(compW / srcW, compH / srcH);
      w = srcW * scale;
      h = srcH * scale;
      break;
    }
    case ImportPlacementSizeMode::Stretch:
      w = compW;
      h = compH;
      break;
    }
    const QPointF center = importPlacementSession_.placementCenter;
    return QRectF(center.x() - w * 0.5, center.y() - h * 0.5, w, h);
  }

  void applyImportPlacementMode() {
    auto layer = importPlacementSession_.targetLayer;
    if (!renderController_ || !layer) {
      return;
    }
    const QRectF bounds = importPlacementBounds(importPlacementSession_.sizeMode);
    if (!bounds.isValid()) {
      return;
    }
    const auto comp = ArtifactProjectService::instance()
                          ? ArtifactProjectService::instance()->currentComposition().lock()
                          : ArtifactCompositionPtr{};
    const ArtifactCore::RationalTime time(
        comp ? comp->framePosition().framePosition() : 0, 30000);
    auto& t3 = layer->transform3D();
    t3.setPosition(time, static_cast<float>(bounds.center().x()),
                   static_cast<float>(bounds.center().y()));
    t3.setScale(time,
                static_cast<float>(bounds.width() /
                                   std::max<double>(1.0, static_cast<double>(importPlacementSession_.sourceSize.width()))),
                static_cast<float>(bounds.height() /
                                   std::max<double>(1.0, static_cast<double>(importPlacementSession_.sourceSize.height()))));
    layer->setDirty(LayerDirtyFlag::Transform);
    layer->changed();
  }

  void refreshImportPlacementOverlay(ArtifactCompositionEditor *owner) {
    if (!renderController_) {
      return;
    }
    if (!importPlacementSession_.active) {
      renderController_->clearInfoOverlayText();
      syncSelectionState(owner);
      return;
    }
    const auto &shortcuts = ArtifactCore::ShortcutBindings::instance();
    const QString detail =
        importPlacementSession_.sizeAdjustSupported
            ? QStringLiteral("Mode: %1 | S:%2  Shift+S:%3  Enter:%4  Esc:%5  R:%6")
                  .arg(importPlacementModeLabel(),
                       shortcuts.shortcutText(ArtifactCore::ShortcutId::ImportPlacementNextSizeMode),
                       shortcuts.shortcutText(ArtifactCore::ShortcutId::ImportPlacementPreviousSizeMode),
                       shortcuts.shortcutText(ArtifactCore::ShortcutId::ImportPlacementConfirm),
                       shortcuts.shortcutText(ArtifactCore::ShortcutId::ImportPlacementCancel),
                       shortcuts.shortcutText(ArtifactCore::ShortcutId::ImportPlacementReset))
            : QStringLiteral("Mode: Placement | Enter:%1  Esc:%2")
                  .arg(shortcuts.shortcutText(ArtifactCore::ShortcutId::ImportPlacementConfirm),
                       shortcuts.shortcutText(ArtifactCore::ShortcutId::ImportPlacementCancel));
    renderController_->setInfoOverlayText(QStringLiteral("Smart Import Placement"), detail);
    syncOverlayGeometry(owner);
  }

  void startImportPlacementSession(ArtifactCompositionEditor *owner,
                                   const QString &sourcePath,
                                   const QString &layerName,
                                   const QSize &sourceSize,
                                   const ArtifactAbstractLayerPtr &targetLayer,
                                   bool sizeAdjustSupported = true) {
    auto *svc = ArtifactProjectService::instance();
    auto comp = svc ? svc->currentComposition().lock() : ArtifactCompositionPtr{};
    if (!svc || !comp || !targetLayer) {
      return;
    }
    importPlacementSession_ = {};
    importPlacementSession_.active = true;
    importPlacementSession_.targetLayer = targetLayer;
    importPlacementSession_.sizeAdjustSupported = sizeAdjustSupported;
    importPlacementSession_.sourcePath = sourcePath;
    importPlacementSession_.layerName = layerName;
    importPlacementSession_.sourceSize = sourceSize;
    importPlacementSession_.compositionSize = comp->settings().compositionSize();
    importPlacementSession_.placementCenter = QPointF(
        importPlacementSession_.compositionSize.width() * 0.5,
        importPlacementSession_.compositionSize.height() * 0.5);
    importPlacementSession_.originalBounds = targetLayer->transformedBoundingBox();
    applyImportPlacementMode();
    refreshImportPlacementOverlay(owner);
  }

  void finishImportPlacementSession(ArtifactCompositionEditor *owner, bool commit) {
    if (!importPlacementSession_.active) {
      return;
    }
    if (!commit && importPlacementSession_.targetLayer) {
      if (auto *svc = ArtifactProjectService::instance()) {
        const auto comp = svc->currentComposition().lock();
        if (comp) {
          svc->removeLayerFromComposition(comp->id(),
                                          importPlacementSession_.targetLayer->id());
        }
      }
    }
    importPlacementSession_ = {};
    if (renderController_) {
      renderController_->clearInfoOverlayText();
    }
    syncSelectionState(owner);
  }

  bool handleImportPlacementKeyPress(ArtifactCompositionEditor *owner,
                                     QKeyEvent *event) {
    if (!event || !importPlacementSession_.active) {
      return false;
    }
    auto &shortcuts = ArtifactCore::ShortcutBindings::instance();
    if (shortcuts.matchesInContext(event, ArtifactCore::ShortcutId::ImportPlacementNextSizeMode, QStringLiteral("Modal.Import"))) {
      if (!importPlacementSession_.sizeAdjustSupported) {
        return false;
      }
      importPlacementSession_.sizeMode = static_cast<ImportPlacementSizeMode>(
          (static_cast<int>(importPlacementSession_.sizeMode) + 1) % 4);
      applyImportPlacementMode();
      refreshImportPlacementOverlay(owner);
      event->accept();
      return true;
    }
    if (shortcuts.matchesInContext(event, ArtifactCore::ShortcutId::ImportPlacementPreviousSizeMode, QStringLiteral("Modal.Import"))) {
      if (!importPlacementSession_.sizeAdjustSupported) {
        return false;
      }
      importPlacementSession_.sizeMode = static_cast<ImportPlacementSizeMode>(
          (static_cast<int>(importPlacementSession_.sizeMode) + 3) % 4);
      applyImportPlacementMode();
      refreshImportPlacementOverlay(owner);
      event->accept();
      return true;
    }
    if (shortcuts.matchesInContext(event, ArtifactCore::ShortcutId::ImportPlacementReset, QStringLiteral("Modal.Import"))) {
      if (!importPlacementSession_.sizeAdjustSupported) {
        return false;
      }
      importPlacementSession_.sizeMode = ImportPlacementSizeMode::Original;
      applyImportPlacementMode();
      refreshImportPlacementOverlay(owner);
      event->accept();
      return true;
    }
    if (shortcuts.matchesInContext(event, ArtifactCore::ShortcutId::ImportPlacementConfirm, QStringLiteral("Modal.Import"))) {
      finishImportPlacementSession(owner, true);
      event->accept();
      return true;
    }
    if (shortcuts.matchesInContext(event, ArtifactCore::ShortcutId::ImportPlacementCancel, QStringLiteral("Modal.Import"))) {
      finishImportPlacementSession(owner, false);
      event->accept();
      return true;
    }
    return false;
  }

  void syncSelectionState(ArtifactCompositionEditor *owner) {
    if (!owner || !renderController_) {
      return;
    }
    const auto comp = renderController_->composition();
    auto *selection = ArtifactLayerSelectionManager::instance();
    const auto currentSelection =
        selection ? selection->currentLayer() : ArtifactAbstractLayerPtr{};
    const auto current =
        currentSelection && comp ? comp->layerById(currentSelection->id())
                                 : ArtifactAbstractLayerPtr{};
    const int selectedCount =
        selection ? selection->selectedLayers().size() : 0;
    auto *playback = ArtifactPlaybackService::instance();
    const QString statusText =
        playback && playback->isPlaying() ? QStringLiteral("Status: playback")
                                          : QStringLiteral("Status: idle");

    // Guard: if the selection manager reports no current layer, but the
    // previously-selected layer still exists in the composition, preserve the
    // gizmo. This prevents spurious selection clears triggered by deferred
    // syncSelectionState() calls that race with property-edit notifications.
    if (!current) {
      const auto prevId = renderController_->selectedLayerId();
      if (!prevId.isNil()) {
        if (comp && comp->layerById(prevId)) {
          selectionSyncQueued_ = false;
          return;
        }
      }
    }

    renderController_->setSelectedLayerId(
        current ? current->id() : ArtifactCore::LayerID::Nil());
    if (current) {
      const QString layerName = current->layerName().trimmed();
      const QString title =
          layerName.isEmpty() ? current->id().toString() : layerName;
      const auto *toolManager =
          ArtifactApplicationManager::instance()
              ? ArtifactApplicationManager::instance()->toolManager()
              : nullptr;
      const QString activeToolLabel =
          toolManager && toolManager->activeTool() == ToolType::Pen
              ? QStringLiteral("Mask editing")
              : toolManager && toolManager->activeTool() == ToolType::Shape
                    ? QStringLiteral("Shape modeling")
              : QStringLiteral("Transform/Select");
      const auto compareMode = renderController_->compareMode();
      const QString compareLabel =
          compareMode == CompositionCompareMode::Off
              ? QStringLiteral("Compare: Off")
              : QStringLiteral("Compare: %1")
                    .arg(compareMode == CompositionCompareMode::A
                             ? QStringLiteral("A")
                             : compareMode == CompositionCompareMode::B
                                   ? QStringLiteral("B")
                                   : QStringLiteral("Diff"));
      const QString referenceLabel =
          renderController_->isReferencePinned()
              ? QStringLiteral("Ref: pinned @ frame %1")
                    .arg(renderController_->referenceFrame())
              : QStringLiteral("Ref: free");
      QString detail =
          selectedCount <= 1
              ? QStringLiteral("Selection: 1 layer")
              : QStringLiteral("Selection: %1 layers").arg(selectedCount);
      if (selectedCount == 1) {
        if (const auto shape =
                ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(current)) {
          detail = QStringLiteral("Selection: 1 layer | %1")
                       .arg(shapeSelectionDetail(shape));
        }
      }
      renderController_->setInfoOverlayText(
          QStringLiteral("Current: %1").arg(title),
          QStringLiteral("%1 | %2 | %3 | %4 | %5")
              .arg(detail, activeToolLabel, compareLabel, referenceLabel,
                   statusText));
    } else {
      renderController_->setInfoOverlayText(
          QStringLiteral("Current: Composition Editor"),
          selectedCount <= 0
              ? QStringLiteral("Selection: 0 layers | Tool: Mask editing | Compare: Off | Ref: free | Status: idle | Open a composition")
              : QStringLiteral("Selection: %1 layers | Tool: Mask editing | Compare: Off | Ref: free | %2").arg(selectedCount).arg(statusText));
    }
    if (editTextAction_) {
      editTextAction_->setEnabled(
          selectedCount == 1 && current &&
          ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(current));
    }
    syncChromeSummary(owner);
    syncOverlayGeometry(owner);
    refreshTrackerPanel();
  }

  void refreshTrackerPanel() {
    if (!trackerPanel_) {
      return;
    }
    auto *controller = activeRenderController();
    if (!controller) {
      if (trackerPanelModeLabel_) trackerPanelModeLabel_->setText(trackerPanelText(QStringLiteral("mode.point"), QStringLiteral("Point Tracker")));
      if (trackerSessionNamePanelLabel_) trackerSessionNamePanelLabel_->setText(trackerPanelText(QStringLiteral("session.none"), QStringLiteral("No tracker session")));
      if (trackerPanelSourceLabel_) trackerPanelSourceLabel_->setText(trackerPanelText(QStringLiteral("source.no_composition"), QStringLiteral("Source: No active composition")));
      if (trackerPanelTargetLabel_) trackerPanelTargetLabel_->setText(trackerPanelText(QStringLiteral("source.no_composition"), QStringLiteral("Source: No active composition")));
      if (trackerSourcePreviousPanelButton_) trackerSourcePreviousPanelButton_->setEnabled(false);
      if (trackerSourceNextPanelButton_) trackerSourceNextPanelButton_->setEnabled(false);
      if (trackerSourceUseSelectionPanelButton_) trackerSourceUseSelectionPanelButton_->setEnabled(false);
      if (trackerPanelQualityLabel_) trackerPanelQualityLabel_->setText(trackerPanelText(QStringLiteral("quality.confidence_empty"), QStringLiteral("Confidence —")));
      if (trackerPanelProblemsLabel_) trackerPanelProblemsLabel_->setText(trackerPanelText(QStringLiteral("quality.problem_frames_empty"), QStringLiteral("Problem frames —")));
      if (trackerPanelFrameReviewLabel_) trackerPanelFrameReviewLabel_->setText(
          trackerPanelText(QStringLiteral("quality.frame_unavailable"), QStringLiteral("Frame %1 • No result")).arg(0));
      if (trackerPanelConfidenceChart_)
        trackerPanelConfidenceChart_->setSamples(nullptr, nullptr, nullptr, 0, 0.5);
      if (trackerPanelFramesLabel_) trackerPanelFramesLabel_->setText(trackerPanelText(QStringLiteral("quality.tracked_frames_empty"), QStringLiteral("Frames —")));
      if (trackerPanelStatusLabel_) trackerPanelStatusLabel_->setText(trackerPanelText(QStringLiteral("status.no_composition"), QStringLiteral("No active composition")));
      if (trackerPanelProgress_) trackerPanelProgress_->setValue(0);
      if (trackerApplyPositionPanelButton_) trackerApplyPositionPanelButton_->setEnabled(false);
      if (trackerApplyAnchorPanelButton_) trackerApplyAnchorPanelButton_->setEnabled(false);
      if (trackerApplyAllPanelButton_) trackerApplyAllPanelButton_->setEnabled(false);
      if (trackerApplyCornerPinPanelButton_) trackerApplyCornerPinPanelButton_->setEnabled(false);
      if (trackerApplyMaskPanelButton_) trackerApplyMaskPanelButton_->setEnabled(false);
      if (trackerMaskPathPreviousPanelButton_) trackerMaskPathPreviousPanelButton_->setEnabled(false);
      if (trackerMaskPathNextPanelButton_) trackerMaskPathNextPanelButton_->setEnabled(false);
      if (trackerMaskPathPanelLabel_) trackerMaskPathPanelLabel_->setText(QString());
      if (trackerPointModePanelButton_) trackerPointModePanelButton_->setEnabled(false);
      if (trackerPlanarModePanelButton_) trackerPlanarModePanelButton_->setEnabled(false);
      if (trackerTrackBackwardPanelButton_) trackerTrackBackwardPanelButton_->setEnabled(false);
      if (trackerStepBackwardPanelButton_) trackerStepBackwardPanelButton_->setEnabled(false);
      if (trackerStopPanelButton_) trackerStopPanelButton_->setEnabled(false);
      if (trackerTrackForwardPanelButton_) trackerTrackForwardPanelButton_->setEnabled(false);
      if (trackerStepForwardPanelButton_) trackerStepForwardPanelButton_->setEnabled(false);
      if (trackerTrackAllPanelButton_) trackerTrackAllPanelButton_->setEnabled(false);
      if (trackerReviewProblemsPanelButton_) trackerReviewProblemsPanelButton_->setEnabled(false);
      if (trackerReviewPreviousProblemPanelButton_) trackerReviewPreviousProblemPanelButton_->setEnabled(false);
      if (trackerSmoothPanelButton_) trackerSmoothPanelButton_->setEnabled(false);
      if (trackerRemoveOutliersPanelButton_) trackerRemoveOutliersPanelButton_->setEnabled(false);
      if (trackerFilterConfidencePanelButton_) trackerFilterConfidencePanelButton_->setEnabled(false);
      if (trackerCreatePanelButton_) trackerCreatePanelButton_->setEnabled(false);
      if (trackerDeletePanelButton_) trackerDeletePanelButton_->setEnabled(false);
      if (trackerSessionPreviousPanelButton_) trackerSessionPreviousPanelButton_->setEnabled(false);
      if (trackerSessionNextPanelButton_) trackerSessionNextPanelButton_->setEnabled(false);
      if (trackerGeometryPanelButton_) trackerGeometryPanelButton_->setEnabled(false);
      if (trackerResetPanelButton_) trackerResetPanelButton_->setEnabled(false);
      if (trackerAddPointPanelButton_) trackerAddPointPanelButton_->setEnabled(false);
      if (trackerAddPointPanelButton_) trackerAddPointPanelButton_->setChecked(false);
      if (trackerRemovePointPanelButton_) trackerRemovePointPanelButton_->setEnabled(false);
      if (trackerPointControlsPanel_) trackerPointControlsPanel_->setVisible(false);
      if (trackerPointCountPanelLabel_) {
        trackerPointCountPanelLabel_->setText(
            trackerPanelText(QStringLiteral("setup.point_count"),
                             QStringLiteral("Tracking points: %1"))
                .arg(0));
      }
      if (trackerMethodPanelButton_) trackerMethodPanelButton_->setEnabled(false);
      if (trackerConfidenceDownPanelButton_) trackerConfidenceDownPanelButton_->setEnabled(false);
      if (trackerConfidenceUpPanelButton_) trackerConfidenceUpPanelButton_->setEnabled(false);
      return;
    }
    const bool tracking = controller->trackerJobRunning();
    const bool cancelling = controller->trackerCancellationRequested();
    const bool hasSession = controller->trackerHasSession();
    const bool planar = controller->trackerModeLabel().contains(
        QStringLiteral("Planar"), Qt::CaseInsensitive);
    if (trackerPanelModeLabel_) {
      trackerPanelModeLabel_->setText(
          trackerPanelText(planar ? QStringLiteral("mode.planar")
                                  : QStringLiteral("mode.point"),
                           planar ? QStringLiteral("Planar Tracker")
                                  : QStringLiteral("Point Tracker")));
    }
    const bool hasResult = controller->trackerHasResult();
    const bool pointPlacementArmed =
        controller->trackerPointPlacementArmed();
    const int trackerPointCount = controller->trackerTrackPointCount();
    const bool lastJobFailed = controller->trackerLastJobFailed();
    const int problemFrameCount = controller->trackerProblemFrameCount();
    if (trackerPanelConfidenceChart_) {
      std::array<float, TrackerConfidenceChart::SampleCapacity> samples{};
      std::array<float, TrackerConfidenceChart::SampleCapacity> times{};
      std::array<bool, TrackerConfidenceChart::SampleCapacity> breaks{};
      const int sampleCount = tracking
                                  ? 0
                                  : controller->trackerConfidenceSamples(
                                        samples.data(),
                                        times.data(),
                                        breaks.data(),
                                        TrackerConfidenceChart::SampleCapacity);
      trackerPanelConfidenceChart_->setSamples(
          samples.data(), times.data(), breaks.data(), sampleCount,
          controller->trackerConfidenceThreshold());
    }
    const int resultFrameCount = controller->trackerResultFrameCount();
    const auto composition = controller->composition();
    auto *playbackService = ArtifactPlaybackService::instance();
    const bool playbackOwnsComposition = composition && playbackService &&
        playbackService->currentComposition() == composition;
    const bool playbackAllowsStep = playbackOwnsComposition &&
        !playbackService->isPlaying();
    const auto targetLayer = composition
        ? composition->layerById(controller->selectedLayerId())
        : ArtifactAbstractLayerPtr{};
    const auto sourceLayer = composition
        ? composition->layerById(controller->trackerSourceLayerId())
        : ArtifactAbstractLayerPtr{};
    QString sourceName;
    if (sourceLayer) {
      sourceName = sourceLayer->layerName().trimmed();
      if (sourceName.isEmpty()) sourceName = sourceLayer->id().toString();
    }
    QString targetName;
    if (targetLayer) {
      targetName = targetLayer->layerName().trimmed();
      if (targetName.isEmpty()) {
        targetName = targetLayer->id().toString();
      }
    }
    const bool hasImageSource = sourceLayer &&
        ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(sourceLayer);
    if (trackerPanelSourceLabel_) {
      trackerPanelSourceLabel_->setText(
          sourceName.isEmpty()
              ? trackerPanelText(QStringLiteral("source.select_image"),
                                 QStringLiteral("Source: Select an image layer"))
              : trackerPanelText(QStringLiteral("source.source_line"),
                                 QStringLiteral("Tracking source: %1%2"))
                    .arg(sourceName,
                         hasImageSource
                             ? QString()
                             : trackerPanelText(QStringLiteral("source.not_trackable_suffix"),
                                                QStringLiteral(" (not trackable)"))));
      trackerPanelSourceLabel_->setToolTip(
          trackerPanelText(QStringLiteral("source.source_tooltip"),
                           QStringLiteral("Tracking reads this still-image or image-sequence layer. The selected Composition layer remains the apply target.")));
    }
    if (trackerPanelTargetLabel_) {
      trackerPanelTargetLabel_->setText(
          targetName.isEmpty()
              ? trackerPanelText(QStringLiteral("source.select_target"),
                                 QStringLiteral("Apply target: Select a layer"))
              : trackerPanelText(QStringLiteral("source.target_line"),
                                 QStringLiteral("Apply target: %1"))
                    .arg(targetName));
      trackerPanelTargetLabel_->setToolTip(
          trackerPanelText(
              QStringLiteral("source.tooltip"),
              QStringLiteral("Tracking reads the source above. Bake Position can create Null layers; Anchor, Corner Pin, and Mask use the selected target layer.")));
    }
    const bool hasTrackableSources = composition && std::any_of(
        composition->allLayerRef().begin(), composition->allLayerRef().end(),
        [](const auto& layer) {
          return layer && dynamic_cast<ArtifactImageLayer*>(layer.get());
        });
    if (trackerSourcePreviousPanelButton_) {
      trackerSourcePreviousPanelButton_->setEnabled(
          !tracking && !hasResult && hasTrackableSources);
    }
    if (trackerSourceNextPanelButton_) {
      trackerSourceNextPanelButton_->setEnabled(
          !tracking && !hasResult && hasTrackableSources);
    }
    if (trackerSourceUseSelectionPanelButton_) {
      const bool selectedLayerIsImage = targetLayer &&
          ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(targetLayer);
      trackerSourceUseSelectionPanelButton_->setEnabled(
          !tracking && !hasResult && selectedLayerIsImage);
    }
    if (trackerPointModePanelButton_) {
      trackerPointModePanelButton_->setChecked(!planar);
      trackerPointModePanelButton_->update();
    }
    if (trackerPlanarModePanelButton_) {
      trackerPlanarModePanelButton_->setChecked(planar);
      trackerPlanarModePanelButton_->update();
    }
    if (trackerPointModePanelButton_) {
      trackerPointModePanelButton_->setEnabled(!tracking && composition);
    }
    if (trackerPlanarModePanelButton_) {
      trackerPlanarModePanelButton_->setEnabled(!tracking && composition);
    }
    if (trackerCreatePanelButton_) {
      trackerCreatePanelButton_->setEnabled(
          !tracking && composition);
    }
    if (trackerDeletePanelButton_) trackerDeletePanelButton_->setEnabled(!tracking && hasSession);
    if (trackerSessionNamePanelLabel_) {
      const QString sessionLabel = controller->trackerSessionLabel();
      trackerSessionNamePanelLabel_->setText(
          sessionLabel.isEmpty()
              ? trackerPanelText(QStringLiteral("session.none"),
                                 QStringLiteral("No tracker session"))
              : sessionLabel);
    }
    const bool hasMultipleTrackerSessions =
        controller->trackerSessionCount() > 1;
    if (trackerSessionPreviousPanelButton_) {
      trackerSessionPreviousPanelButton_->setEnabled(
          !tracking && hasMultipleTrackerSessions);
    }
    if (trackerSessionNextPanelButton_) {
      trackerSessionNextPanelButton_->setEnabled(
          !tracking && hasMultipleTrackerSessions);
    }
    if (trackerGeometryPanelButton_) trackerGeometryPanelButton_->setEnabled(!tracking);
    if (trackerResetPanelButton_) trackerResetPanelButton_->setEnabled(!tracking && hasSession);
    if (trackerPointCountPanelLabel_) {
      trackerPointCountPanelLabel_->setText(
          trackerPanelText(QStringLiteral("setup.point_count"),
                           QStringLiteral("Tracking points: %1"))
              .arg(trackerPointCount));
    }
    if (trackerAddPointPanelButton_) {
      trackerAddPointPanelButton_->setChecked(pointPlacementArmed);
      trackerAddPointPanelButton_->setEnabled(
          !tracking && hasSession && !planar && !hasResult);
    }
    if (trackerRemovePointPanelButton_) {
      trackerRemovePointPanelButton_->setEnabled(
          !tracking && hasSession && !planar && !hasResult &&
          trackerPointCount > 0);
    }
    if (trackerPointControlsPanel_) {
      trackerPointControlsPanel_->setVisible(!planar);
    }
    const int methodIndex = std::clamp(controller->trackerMethodIndex(), 0, 3);
    const std::array<QString, 4> methodKeys{
        QStringLiteral("settings.method.optical_flow"),
        QStringLiteral("settings.method.feature_based"),
        QStringLiteral("settings.method.template_match"),
        QStringLiteral("settings.method.hybrid")};
    const std::array<QString, 4> methodFallbacks{
        QStringLiteral("Optical Flow"), QStringLiteral("Feature Based"),
        QStringLiteral("Template Match"), QStringLiteral("Hybrid")};
    if (trackerMethodPanelButton_) {
      trackerMethodPanelButton_->setText(
          trackerPanelText(QStringLiteral("settings.method_label"),
                           QStringLiteral("Method: %1"))
              .arg(trackerPanelText(methodKeys[static_cast<std::size_t>(methodIndex)],
                                    methodFallbacks[static_cast<std::size_t>(methodIndex)])));
      trackerMethodPanelButton_->setEnabled(!tracking && hasSession);
    }
    const QString thresholdText =
        trackerPanelText(QStringLiteral("settings.confidence_threshold"),
                         QStringLiteral("Confidence threshold: %1%"))
            .arg(controller->trackerConfidenceThreshold() * 100.0, 0, 'f', 0);
    if (trackerConfidenceThresholdPanelLabel_) {
      trackerConfidenceThresholdPanelLabel_->setText(thresholdText);
    }
    if (trackerConfidenceDownPanelButton_) {
      trackerConfidenceDownPanelButton_->setEnabled(
          !tracking && hasSession && controller->trackerConfidenceThreshold() > 0.0);
    }
    if (trackerConfidenceUpPanelButton_) {
      trackerConfidenceUpPanelButton_->setEnabled(
          !tracking && hasSession && controller->trackerConfidenceThreshold() < 1.0);
    }
    if (trackerTrackBackwardPanelButton_) trackerTrackBackwardPanelButton_->setEnabled(!tracking && hasImageSource);
    bool canStepBackward = false;
    bool canStepForward = false;
    if (composition) {
      const auto frameRange = playbackOwnsComposition
                                  ? playbackService->playableRange()
                                  : composition->frameRange();
      const int64_t currentFrame = playbackOwnsComposition
          ? playbackService->currentFrame().framePosition()
          : composition->framePosition().framePosition();
      canStepBackward = frameRange.isValid() &&
                        currentFrame > frameRange.start();
      canStepForward = frameRange.isValid() &&
                       currentFrame < frameRange.end();
    }
    if (trackerStepBackwardPanelButton_) {
      trackerStepBackwardPanelButton_->setEnabled(
          !tracking && playbackAllowsStep && hasImageSource &&
          canStepBackward);
      trackerStepBackwardPanelButton_->setToolTip(
          trackerPanelText(
              !playbackOwnsComposition
                  ? QStringLiteral("analyze.step_requires_playback")
                  : playbackAllowsStep
                      ? QStringLiteral("analyze.step_backward")
                      : QStringLiteral("analyze.step_requires_pause"),
              !playbackOwnsComposition
                  ? QStringLiteral("Activate this composition in Playback to track one frame")
                  : playbackAllowsStep
                  ? QStringLiteral("Track one frame backward")
                  : QStringLiteral("Pause playback before tracking one frame")));
    }
    if (trackerStepForwardPanelButton_) {
      trackerStepForwardPanelButton_->setEnabled(
          !tracking && playbackAllowsStep && hasImageSource &&
          canStepForward);
      trackerStepForwardPanelButton_->setToolTip(
          trackerPanelText(
              !playbackOwnsComposition
                  ? QStringLiteral("analyze.step_requires_playback")
                  : playbackAllowsStep
                      ? QStringLiteral("analyze.step_forward")
                      : QStringLiteral("analyze.step_requires_pause"),
              !playbackOwnsComposition
                  ? QStringLiteral("Activate this composition in Playback to track one frame")
                  : playbackAllowsStep
                  ? QStringLiteral("Track one frame forward")
                  : QStringLiteral("Pause playback before tracking one frame")));
    }
    if (trackerStopPanelButton_) trackerStopPanelButton_->setEnabled(tracking && !cancelling);
    if (trackerTrackForwardPanelButton_) trackerTrackForwardPanelButton_->setEnabled(!tracking && hasImageSource);
    if (trackerTrackAllPanelButton_) trackerTrackAllPanelButton_->setEnabled(!tracking && hasImageSource);
    if (trackerReviewProblemsPanelButton_) {
      trackerReviewProblemsPanelButton_->setEnabled(
          hasResult && !tracking && problemFrameCount > 0 &&
          playbackOwnsComposition);
      trackerReviewProblemsPanelButton_->setToolTip(
          trackerPanelText(
              playbackOwnsComposition
                  ? QStringLiteral("quality.review_tooltip")
                  : QStringLiteral("quality.review_requires_playback"),
              playbackOwnsComposition
                  ? QStringLiteral("Jump to the next problem frame")
                  : QStringLiteral("Activate this composition in Playback to review problem frames")));
    }
    if (trackerReviewPreviousProblemPanelButton_) {
      trackerReviewPreviousProblemPanelButton_->setEnabled(
          hasResult && !tracking && problemFrameCount > 0 &&
          playbackOwnsComposition);
      trackerReviewPreviousProblemPanelButton_->setToolTip(
          trackerPanelText(
              playbackOwnsComposition
                  ? QStringLiteral("quality.review_previous_tooltip")
                  : QStringLiteral("quality.review_requires_playback"),
              playbackOwnsComposition
                  ? QStringLiteral("Jump to the previous problem frame")
                  : QStringLiteral("Activate this composition in Playback to review problem frames")));
    }
    if (trackerSmoothPanelButton_) trackerSmoothPanelButton_->setEnabled(hasResult && !tracking && resultFrameCount >= 5);
    if (trackerRemoveOutliersPanelButton_) trackerRemoveOutliersPanelButton_->setEnabled(hasResult && !tracking);
    if (trackerFilterConfidencePanelButton_) trackerFilterConfidencePanelButton_->setEnabled(hasResult && !tracking);
    const bool canApply = hasResult && !tracking;
    const int maskPathCount = controller->trackerMaskPathCount();
    const int selectedMaskIndex = controller->trackerMaskIndex();
    const int selectedMaskPathIndex = controller->trackerMaskPathIndex();
    const auto *selectedMask = targetLayer && selectedMaskIndex >= 0 &&
                                       selectedMaskIndex < targetLayer->maskCount()
                                   ? targetLayer->maskView(selectedMaskIndex)
                                   : nullptr;
    const bool hasMaskTarget = selectedMask && selectedMaskPathIndex >= 0 &&
                               selectedMaskPathIndex < selectedMask->maskPathCount();
    if (trackerMaskPathPanelLabel_) {
      trackerMaskPathPanelLabel_->setText(
          maskPathCount > 0 && hasMaskTarget
              ? trackerPanelText(QStringLiteral("apply.mask_target"), QStringLiteral("Mask %1 • Path %2"))
                    .arg(selectedMaskIndex + 1).arg(selectedMaskPathIndex + 1)
              : trackerPanelText(QStringLiteral("apply.mask_target_empty"), QStringLiteral("No mask paths")));
    }
    if (trackerMaskPathPreviousPanelButton_)
      trackerMaskPathPreviousPanelButton_->setEnabled(maskPathCount > 1 && planar && !tracking);
    if (trackerMaskPathNextPanelButton_)
      trackerMaskPathNextPanelButton_->setEnabled(maskPathCount > 1 && planar && !tracking);
    if (trackerApplyPositionPanelButton_) trackerApplyPositionPanelButton_->setEnabled(canApply && !planar);
    if (trackerApplyAnchorPanelButton_) trackerApplyAnchorPanelButton_->setEnabled(canApply && !planar && targetLayer);
    if (trackerApplyAllPanelButton_) trackerApplyAllPanelButton_->setEnabled(canApply && !planar);
    if (trackerApplyCornerPinPanelButton_) trackerApplyCornerPinPanelButton_->setEnabled(canApply && planar && targetLayer);
    if (trackerApplyMaskPanelButton_) trackerApplyMaskPanelButton_->setEnabled(canApply && planar && hasMaskTarget);
    if (trackerPanelProgress_) {
      trackerPanelProgress_->setValue(
          tracking ? static_cast<int>(controller->trackerOverallProgress() * 100.0)
                   : (controller->trackerHasResult() ? 100 : 0));
      trackerPanelProgress_->setTextVisible(tracking);
    }
    if (trackerPanelQualityLabel_) {
      trackerPanelQualityLabel_->setText(
          tracking
              ? cancelling
                    ? trackerPanelText(QStringLiteral("quality.cancelling"), QStringLiteral("Cancelling…"))
                    : trackerPanelText(QStringLiteral("quality.tracking"), QStringLiteral("Tracking…"))
              : controller->trackerHasResult()
                    ? trackerPanelText(QStringLiteral("quality.confidence"), QStringLiteral("Confidence %1%"))
                          .arg(controller->trackerAverageConfidence() * 100.0, 0, 'f', 1)
                    : trackerPanelText(QStringLiteral("quality.confidence_empty"), QStringLiteral("Confidence —")));
    }
    if (trackerPanelProblemsLabel_) {
      trackerPanelProblemsLabel_->setText(
          tracking
              ? trackerPanelText(QStringLiteral("quality.problem_frames_empty"), QStringLiteral("Problem frames —"))
              : trackerPanelText(QStringLiteral("quality.problem_frames"), QStringLiteral("Problem frames %1"))
                    .arg(controller->trackerProblemFrameCount()));
    }
    if (trackerPanelFramesLabel_) {
      trackerPanelFramesLabel_->setText(
          tracking
              ? trackerPanelText(QStringLiteral("quality.tracked_frames_empty"), QStringLiteral("Tracked frames —"))
              : trackerPanelText(QStringLiteral("quality.tracked_frames"), QStringLiteral("Tracked frames %1"))
                    .arg(controller->trackerResultFrameCount()));
    }
    if (trackerPanelStatusLabel_) {
      QString statusText;
      if (tracking && cancelling) {
        statusText = trackerPanelText(QStringLiteral("status.cancelling"),
                                      QStringLiteral("Cancelling…"));
      } else if (tracking) {
        statusText = trackerPanelText(QStringLiteral("status.analyzing"),
                                      QStringLiteral("Analyzing…"));
      } else if (pointPlacementArmed) {
        statusText = trackerPanelText(
            QStringLiteral("status.add_point"),
            QStringLiteral("Click in the viewport to place a tracking point"));
      } else if (cancelling && hasSession) {
        statusText = trackerPanelText(
            QStringLiteral("status.cancelled"),
            QStringLiteral("Cancelled; partial result was not accepted"));
      } else if (lastJobFailed && hasSession) {
        statusText = trackerPanelText(
            QStringLiteral("status.failed"),
            QStringLiteral("Tracking failed; check source and track geometry"));
      } else if (hasResult) {
        statusText = trackerPanelText(QStringLiteral("status.result_ready"),
                                      QStringLiteral("Tracking result ready"));
      } else if (!hasImageSource) {
        statusText = trackerPanelText(
            QStringLiteral("status.select_source"),
            QStringLiteral("Select a still-image or image-sequence layer"));
      } else if (!hasSession) {
        statusText = trackerPanelText(
            QStringLiteral("status.create_session"),
            QStringLiteral("Create a tracker, then set its geometry in the viewport"));
      } else {
        statusText = trackerPanelText(
            QStringLiteral("status.set_geometry"),
            QStringLiteral("Set track geometry in the viewport, then start tracking"));
      }
      trackerPanelStatusLabel_->setText(statusText);
    }
    // Keep the dock's progress and action state current while it is tabbed or
    // hidden too, so reopening the Tracker panel does not show stale status.
    if (tracking || pointPlacementArmed) {
      QTimer::singleShot(100, trackerPanel_, [this]() {
        refreshTrackerPanel();
      });
    }
    if (auto *playback = ArtifactPlaybackService::instance()) {
      refreshTrackerFrameReview(playback->currentFrame().framePosition());
    }
  }

  void refreshTrackerFrameReview(qint64 frame) {
    if (!trackerPanelFrameReviewLabel_) return;
    auto *controller = activeRenderController();
    auto *playback = ArtifactPlaybackService::instance();
    const auto composition = controller ? controller->composition() : nullptr;
    if (!controller || !playback || !composition ||
        playback->currentComposition() != composition) {
      trackerPanelFrameReviewLabel_->setText(
          trackerPanelText(QStringLiteral("quality.frame_unavailable"), QStringLiteral("Frame %1 • No result"))
              .arg(frame));
      return;
    }
    if (playback->isPlaying()) {
      trackerPanelFrameReviewLabel_->setText(
          trackerPanelText(QStringLiteral("quality.frame_live"), QStringLiteral("Live playback")));
      return;
    }
    bool isFailureFrame = false;
    bool isLowConfidence = false;
    int64_t resultFrame = -1;
    const double confidence =
        controller->trackerFrameConfidenceAt(frame, resultFrame, isFailureFrame,
                                             isLowConfidence);
    if (confidence < 0.0) {
      trackerPanelFrameReviewLabel_->setText(
          trackerPanelText(isFailureFrame ? QStringLiteral("quality.frame_failed_no_result")
                                          : QStringLiteral("quality.frame_unavailable"),
                           isFailureFrame ? QStringLiteral("Frame %1 • Tracking failed")
                                          : QStringLiteral("Frame %1 • No result"))
              .arg(frame));
      return;
    }
    const QString qualityKey =
        isFailureFrame && isLowConfidence
            ? QStringLiteral("quality.frame_failure_low_confidence")
            : isFailureFrame ? QStringLiteral("quality.frame_failure")
                             : isLowConfidence ? QStringLiteral("quality.frame_low_confidence")
                                               : QStringLiteral("quality.frame_confidence");
    const QString qualityFallback =
        isFailureFrame && isLowConfidence
            ? QStringLiteral("Nearest result frame %1 • Failure and low confidence • Confidence %2%")
            : isFailureFrame ? QStringLiteral("Nearest result frame %1 • Failure • Confidence %2%")
                             : isLowConfidence ? QStringLiteral("Nearest result frame %1 • Low confidence • %2%")
                                               : QStringLiteral("Nearest result frame %1 • Confidence %2%");
    trackerPanelFrameReviewLabel_->setText(
        trackerPanelText(qualityKey, qualityFallback)
            .arg(resultFrame)
            .arg(confidence * 100.0, 0, 'f', 1));
  }

  bool confirmTrackerBakeIfProblems(QWidget *owner, int problemFrameCount) {
    if (problemFrameCount <= 0) return true;
    QMessageBox prompt(owner);
    prompt.setIcon(QMessageBox::Warning);
    prompt.setWindowTitle(
        trackerPanelText(QStringLiteral("apply.problem_frames_title"),
                         QStringLiteral("Tracking Problems")));
    prompt.setText(
        trackerPanelText(QStringLiteral("apply.problem_frames_confirmation"),
                         QStringLiteral("There are %1 problem frames. Bake can leave gaps at failed frames and use low-confidence values. Review them first, or continue explicitly."))
            .arg(problemFrameCount));
    prompt.setStandardButtons(QMessageBox::Apply | QMessageBox::Cancel);
    prompt.button(QMessageBox::Apply)->setText(
        trackerPanelText(QStringLiteral("apply.confirm_with_problems"),
                         QStringLiteral("Bake Anyway")));
    prompt.button(QMessageBox::Cancel)->setText(
        trackerPanelText(QStringLiteral("apply.cancel_bake"), QStringLiteral("Cancel")));
    prompt.setDefaultButton(QMessageBox::Cancel);
    prompt.setEscapeButton(QMessageBox::Cancel);
    return prompt.exec() == QMessageBox::Apply;
  }

  void syncToolLabel(ArtifactCompositionEditor *owner) {
    if (!owner || !toolModeButton_) {
      return;
    }
    auto *app = ArtifactApplicationManager::instance();
    auto *toolManager = app ? app->toolManager() : nullptr;
    const auto type =
        toolManager ? toolManager->activeTool() : ToolType::Selection;
    if (trackerPanel_) {
      trackerPanel_->setEnabled(activeRenderController() != nullptr);
      refreshTrackerPanel();
      syncOverlayGeometry(owner);
    }
    forceFrontForPlanarEditingTool(type);
    switch (type) {
    case ToolType::Selection:
      toolModeButton_->setText(QStringLiteral("Select"));
      break;
    case ToolType::Hand:
      toolModeButton_->setText(QStringLiteral("Hand"));
      break;
    case ToolType::Pen:
      toolModeButton_->setText(QStringLiteral("Mask"));
      break;
    case ToolType::Shape:
      toolModeButton_->setText(QStringLiteral("Shape"));
      break;
    case ToolType::AnchorPoint:
      toolModeButton_->setText(QStringLiteral("Anchor"));
      break;
    case ToolType::TrackPoint:
      toolModeButton_->setText(QStringLiteral("Track Point"));
      break;
    case ToolType::Brush:
      toolModeButton_->setText(QStringLiteral("Brush"));
      break;
    case ToolType::Fill:
      toolModeButton_->setText(QStringLiteral("Fill"));
      break;
    case ToolType::Clone:
      toolModeButton_->setText(QStringLiteral("Clone"));
      break;
    case ToolType::Eraser:
      toolModeButton_->setText(QStringLiteral("Eraser"));
      break;
    case ToolType::ScrubPreview:
      toolModeButton_->setText(QStringLiteral("Scrub"));
      break;
    case ToolType::RigSelect:
      toolModeButton_->setText(QStringLiteral("Rig Select"));
      break;
    case ToolType::RigWeight:
      toolModeButton_->setText(QStringLiteral("Rig Weight"));
      break;
    case ToolType::Puppet:
      toolModeButton_->setText(QStringLiteral("Puppet"));
      break;
    case ToolType::MotionSketch:
      toolModeButton_->setText(QStringLiteral("Motion Sketch"));
      break;
    case ToolType::Move:
      toolModeButton_->setText(QStringLiteral("Move"));
      break;
    case ToolType::Scale:
      toolModeButton_->setText(QStringLiteral("Scale"));
      break;
    case ToolType::Rotation:
      toolModeButton_->setText(QStringLiteral("Rotate"));
      break;
    case ToolType::Zoom:
      toolModeButton_->setText(QStringLiteral("Zoom"));
      break;
    case ToolType::Ripple:
      toolModeButton_->setText(QStringLiteral("Ripple"));
      break;
    case ToolType::Rolling:
      toolModeButton_->setText(QStringLiteral("Rolling"));
      break;
    case ToolType::Slip:
      toolModeButton_->setText(QStringLiteral("Slip"));
      break;
    case ToolType::Slide:
      toolModeButton_->setText(QStringLiteral("Slide"));
      break;
    default:
      toolModeButton_->setText(QStringLiteral("Tool"));
      break;
    }
    updateAccessibleState(
        toolModeButton_, QStringLiteral("Current editing tool: %1. Open this menu to choose another tool.")
                             .arg(toolModeButton_->text()));
  }

  bool syncPreferredComposition(ArtifactCompositionEditor *owner) {
    if (!owner || !renderController_) {
      return false;
    }

    const auto comp = resolvePreferredComposition();
    if (!comp) {
      return false;
    }

    renderController_->setComposition(comp);
    if (compositionView_) {
      compositionView_->requestInitialFit();
    }
    renderController_->markRenderDirty();
    startupCompositionRetryCount_ = 0;
    syncOverlayGeometry(owner);
    return true;
  }

  void syncOverlayGeometry(ArtifactCompositionEditor *owner) {
    if (!owner || !compositionView_) {
      return;
    }
    const auto comp =
        renderController_ ? renderController_->composition()
                          : ArtifactCompositionPtr{};
    const bool hasComposition = static_cast<bool>(comp);
    const bool hasLayers = comp && !comp->allLayerRef().isEmpty();
    syncToolbarVisibility(hasComposition, hasLayers);
    CompositionViewport *overlayViewport = activeViewport();
    if (!overlayViewport) {
      overlayViewport = compositionView_;
    }
    const QPoint viewportTopLeft =
        overlayViewport->mapTo(owner, QPoint(0, 0));
    const QRect viewportGeometry(viewportTopLeft, overlayViewport->size());
    if (viewportGeometry.isEmpty()) {
      return;
    }
    const int overlayInset = 14;
    const int overlayWidth = std::max(0, viewportGeometry.width() -
                                          overlayInset * 2);

    // The bottom controls duplicate commands already available in the View
    // menu.  Keep the full set while it fits, then retain one compact entry
    // point instead of allowing an overlay to extend past the viewport.
    const bool compactControls = overlayWidth < 760;
    const bool controlDensityChanged =
        compactViewportControls_ != compactControls;
    if (controlDensityChanged) {
      compactViewportControls_ = compactControls;
    }
    if (resolutionCombo_) {
      resolutionCombo_->setVisible(true);
    }
    if (fastPreviewBtn_) {
      fastPreviewBtn_->setVisible(!compactControls);
    }
    if (hdrDisplayBtn_) {
      hdrDisplayBtn_->setVisible(!compactControls);
    }
    if (zoomControlButton_) {
      zoomControlButton_->setVisible(!compactControls);
    }
    if (cameraControlButton_) {
      cameraControlButton_->setToolButtonStyle(
          compactControls ? Qt::ToolButtonIconOnly
                          : Qt::ToolButtonTextBesideIcon);
    }
    if (displayOptionsBtn_) {
      displayOptionsBtn_->setVisible(true);
    }
    if (controlDensityChanged) {
      refreshViewportStateLabels();
    }

    // Tool and zoom controls are part of the external viewer chrome.  Keep
    // the legacy HUD instances dormant so they cannot cover the canvas.

    if (overlayView_) {
      overlayView_->setGeometry(viewportGeometry);
      // A QWidget layered over the native swap-chain surface can occlude the
      // viewport. Keep this legacy full-surface overlay dormant.
      overlayView_->hide();
    }

    const bool showEmptyState = !hasComposition || !hasLayers;
    for (int i = 0; i < kViewportPaneCount; ++i) {
      auto *emptyStateOverlay = emptyStateOverlays_[i];
      const auto *paneState = pane(i);
      // Empty-state guidance belongs to the primary viewport only. Secondary
      // panes remain unobstructed so their native viewport background stays
      // visible in two-up and four-up layouts.
      const bool showInPane =
          showEmptyState && i == 0 && i < activeViewportPaneCount() && paneState &&
          paneState->view && paneState->view->isVisible();
      if (!emptyStateOverlay) {
        continue;
      }
      if (showInPane) {
        const QPoint paneTopLeft =
            paneState->view->mapTo(owner, QPoint(0, 0));
        emptyStateOverlay->setCompositionAvailable(hasComposition);
        const QSize overlaySize =
            emptyStateOverlay->preferredOverlaySize(paneState->view->size());
        const QPoint overlayTopLeft(
            paneTopLeft.x() + (paneState->view->width() - overlaySize.width()) / 2,
            paneTopLeft.y() + (paneState->view->height() - overlaySize.height()) / 2);
        // Keep the transparent native-window overlap limited to the message
        // card itself. The rest of the pane remains the real GPU viewport.
        emptyStateOverlay->setGeometry(QRect(overlayTopLeft, overlaySize));
        if (!emptyStateOverlay->isVisible()) {
          emptyStateOverlay->show();
        }
        emptyStateOverlay->raise();
      } else if (emptyStateOverlay->isVisible()) {
        emptyStateOverlay->hide();
      }
    }
    if (viewOrientationWidget_) {
      const QSize sz = viewOrientationWidget_->sizeHint();
      const int x = std::max(viewportGeometry.left() + overlayInset,
                             viewportGeometry.right() - sz.width() -
                                 overlayInset + 1);
      const int y = viewportGeometry.top() + 24;
      viewOrientationWidget_->setGeometry(x, y, sz.width(), sz.height());
      if (auto *controller = activeRenderController()) {
        viewOrientationWidget_->setOrientationQuaternion(
            controller->viewportOrientationQuaternion());
      }
      // The cube is a convenience control; orientation presets remain
      // available from the View menu when the viewport cannot contain it.
      const bool showNavigator =
          hasComposition && !presentationMode_ && overlayWidth >= sz.width();
      if (viewOrientationWidget_->isVisible() != showNavigator) {
        viewOrientationWidget_->setVisible(showNavigator);
      }
      viewOrientationWidget_->setEnabledState(
          showNavigator && !isMaskNavigationLocked());
      if (viewOrientationWidget_->isVisible()) {
        viewOrientationWidget_->raise();
      }
    }
    const bool showChrome = hasComposition && !presentationMode_;
    if (bottomBar_) {
      if (bottomBar_->isVisible() != showChrome) {
        bottomBar_->setVisible(showChrome);
      }
    }
    if (chromeStrip_) {
      if (chromeStrip_->isVisible() != showChrome) {
        chromeStrip_->setVisible(showChrome);
      }
    }
    if (statusStrip_) {
      if (statusStrip_->isVisible() != showChrome) {
        statusStrip_->setVisible(showChrome);
      }
    }
    if (profilerOverlay_) {
      const QRect vg = viewportGeometry;
      const QSize ps = profilerOverlay_->size();
      profilerOverlay_->move(vg.left() + 8, vg.top() + 8);
      if (profilerOverlay_->isVisible()) {
        profilerOverlay_->raise();
      }
      Q_UNUSED(ps);
    }
  }

  QString viewportChannelDisplayLabel() const {
    QStringList tags;
    switch (viewportChannelDisplayMode_) {
    case ViewportChannelDisplayMode::Color:
      tags << QStringLiteral("RGB");
      break;
    case ViewportChannelDisplayMode::Alpha:
      tags << QStringLiteral("Alpha");
      break;
    case ViewportChannelDisplayMode::ColorAlpha:
      tags << QStringLiteral("RGBA");
      break;
    case ViewportChannelDisplayMode::Red:
      tags << QStringLiteral("Red");
      break;
    case ViewportChannelDisplayMode::Green:
      tags << QStringLiteral("Green");
      break;
    case ViewportChannelDisplayMode::Blue:
      tags << QStringLiteral("Blue");
      break;
    case ViewportChannelDisplayMode::Depth:
      tags << QStringLiteral("Depth+");
      break;
    case ViewportChannelDisplayMode::Emission:
      tags << QStringLiteral("Emission");
      break;
    case ViewportChannelDisplayMode::ObjectId:
      tags << QStringLiteral("Object ID+");
      break;
    case ViewportChannelDisplayMode::MaterialId:
      tags << QStringLiteral("Material ID+");
      break;
    case ViewportChannelDisplayMode::Albedo:
      tags << QStringLiteral("Albedo");
      break;
    case ViewportChannelDisplayMode::AlbedoR:
      tags << QStringLiteral("Alb R");
      break;
    case ViewportChannelDisplayMode::AlbedoG:
      tags << QStringLiteral("Alb G");
      break;
    case ViewportChannelDisplayMode::AlbedoB:
      tags << QStringLiteral("Alb B");
      break;
    case ViewportChannelDisplayMode::Normal:
      tags << QStringLiteral("Normal");
      break;
    case ViewportChannelDisplayMode::NormalX:
      tags << QStringLiteral("Nrm X");
      break;
    case ViewportChannelDisplayMode::NormalY:
      tags << QStringLiteral("Nrm Y");
      break;
    case ViewportChannelDisplayMode::NormalZ:
      tags << QStringLiteral("Nrm Z");
      break;
    case ViewportChannelDisplayMode::Velocity:
      tags << QStringLiteral("Velocity");
      break;
    case ViewportChannelDisplayMode::VelocityX:
      tags << QStringLiteral("Vel X");
      break;
    case ViewportChannelDisplayMode::VelocityY:
      tags << QStringLiteral("Vel Y");
      break;
    case ViewportChannelDisplayMode::Position:
      tags << QStringLiteral("Position");
      break;
    case ViewportChannelDisplayMode::PositionX:
      tags << QStringLiteral("Pos X");
      break;
    case ViewportChannelDisplayMode::PositionY:
      tags << QStringLiteral("Pos Y");
      break;
    case ViewportChannelDisplayMode::PositionZ:
      tags << QStringLiteral("Pos Z");
      break;
    case ViewportChannelDisplayMode::UV:
      tags << QStringLiteral("UV");
      break;
    case ViewportChannelDisplayMode::U:
      tags << QStringLiteral("UV U");
      break;
    case ViewportChannelDisplayMode::V:
      tags << QStringLiteral("UV V");
      break;
    case ViewportChannelDisplayMode::Unpremultiplied:
      tags << QStringLiteral("Straight");
      break;
    case ViewportChannelDisplayMode::Luminance:
      tags << QStringLiteral("Luminance");
      break;
    case ViewportChannelDisplayMode::Matte:
      tags << QStringLiteral("Matte");
      break;
    }
    if (xRayAction_ && xRayAction_->isChecked()) {
      tags << QStringLiteral("X-Ray");
    }
    if (isolationAction_ && isolationAction_->isChecked()) {
      tags << QStringLiteral("Isolate");
    }
    if (gizmoVisibleAction_ && !gizmoVisibleAction_->isChecked()) {
      tags << QStringLiteral("No Gizmo");
    }
    return tags.isEmpty()
               ? QStringLiteral("View")
               : QStringLiteral("View: %1").arg(tags.join(QStringLiteral(" + ")));
  }

  QString gizmoButtonLabel() const {
    const bool visible = !gizmoVisibleAction_ || gizmoVisibleAction_->isChecked();
    if (!visible) {
      return QStringLiteral("Gizmo: OFF");
    }
    QString modeLabel = QStringLiteral("Selection");
    if (renderController_) {
      switch (renderController_->gizmoMode()) {
      case TransformGizmo::Mode::Translation:
        modeLabel = QStringLiteral("Move");
        break;
      case TransformGizmo::Mode::Rotation:
        modeLabel = QStringLiteral("Rotate");
        break;
      case TransformGizmo::Mode::Scale:
        modeLabel = QStringLiteral("Scale");
        break;
      case TransformGizmo::Mode::Full:
        modeLabel = QStringLiteral("Full");
        break;
      case TransformGizmo::Mode::AnchorPoint:
        modeLabel = QStringLiteral("Anchor");
        break;
      default:
        break;
      }
    }
    return QStringLiteral("Gizmo: %1").arg(modeLabel);
  }

  QString shadingButtonTooltip() const {
    QStringList lines;
    lines << QStringLiteral("Viewport shading and channel display");
    lines << QStringLiteral("Current: %1").arg(viewportChannelDisplayLabel());
    lines << QStringLiteral("Alt+2 RGB, Alt+3 Alpha, Alt+4 RGBA");
    return lines.join(QChar::LineFeed);
  }

  QString gizmoButtonTooltip() const {
    QStringList lines;
    lines << QStringLiteral("Transform gizmo mode and visibility");
    lines << QStringLiteral("Current: %1").arg(gizmoButtonLabel());
    lines << QStringLiteral("W = Move, R = Rotate, S = Scale");
    lines << QStringLiteral("Selection = Move axes + frame resize handles");
    return lines.join(QChar::LineFeed);
  }

  QString layerChromeButtonLabel() const {
    return layerChromeVisible_ ? QStringLiteral("Layer Controls: ON")
                               : QStringLiteral("Layer Controls: OFF");
  }

  QString lockViewButtonLabel() const {
    return lockViewToSelection_ ? QStringLiteral("Lock View: ON")
                               : QStringLiteral("Lock View: OFF");
  }

  QString viewportToggleLabel(const QString &name, bool enabled) const {
    return QStringLiteral("%1: %2")
        .arg(name, enabled ? QStringLiteral("ON") : QStringLiteral("OFF"));
  }

  QString previewOrbitButtonLabel() const {
    return previewOrbitMode_ ? QStringLiteral("Preview: ON")
                             : QStringLiteral("Preview: OFF");
  }

  QString previewOrbitButtonTooltip() const {
    QStringList lines;
    lines << QStringLiteral("Temporary view-only navigation session");
    lines << QStringLiteral("Current: %1").arg(previewOrbitButtonLabel());
    lines << QStringLiteral("Alt+Left = Orbit, Middle = Pan, Wheel = Zoom");
    lines << QStringLiteral("Restores the saved orientation / pan / zoom when turned off");
    return lines.join(QChar::LineFeed);
  }

  QString renderSuspendButtonLabel() const {
    return renderSuspendAction_ && renderSuspendAction_->isChecked()
               ? QStringLiteral("Render Hold: ON")
               : QStringLiteral("Render Hold: OFF");
  }

  QString renderSuspendButtonTooltip() const {
    QStringList lines;
    lines << QStringLiteral("Suspend viewport cache invalidation");
    lines << QStringLiteral("Current: %1").arg(renderSuspendButtonLabel());
    lines << QStringLiteral("Useful while inspecting a frozen viewport state");
    return lines.join(QChar::LineFeed);
  }

  void refreshViewportStateLabels() {
    if (zoom100Action_) {
      auto *controller = activeRenderController();
      auto *renderer = controller ? controller->renderer() : nullptr;
      const int zoomPercent = renderer
                                  ? std::max(1, static_cast<int>(std::lround(
                                                    renderer->getZoom() * 100.0f)))
                                  : 100;
      zoom100Action_->setText(QStringLiteral("%1%").arg(zoomPercent));
      zoom100Action_->setToolTip(
          QStringLiteral("Current zoom: %1% (click to reset to 100%)")
              .arg(zoomPercent));
    }
    if (shadingButton_) {
      shadingButton_->setText(viewportChannelDisplayLabel());
      shadingButton_->setToolTip(shadingButtonTooltip());
      updateAccessibleState(
          shadingButton_, QStringLiteral("Current viewport display: %1. Open this menu to choose a display channel.")
                              .arg(viewportChannelDisplayLabel()));
    }
    if (gizmoModeButton_) {
      gizmoModeButton_->setText(gizmoButtonLabel());
      gizmoModeButton_->setToolTip(gizmoButtonTooltip());
      updateAccessibleState(
          gizmoModeButton_, QStringLiteral("Current transform gizmo: %1. Open this menu to change mode or visibility.")
                                .arg(gizmoButtonLabel()));
    }
    if (previewOrbitAction_) {
      previewOrbitAction_->setText(previewOrbitButtonLabel());
      previewOrbitAction_->setToolTip(previewOrbitButtonTooltip());
      previewOrbitAction_->setChecked(previewOrbitMode_);
    }
    if (renderSuspendAction_) {
      renderSuspendAction_->setText(renderSuspendButtonLabel());
      renderSuspendAction_->setToolTip(renderSuspendButtonTooltip());
      const bool checked = renderSuspendAction_->isChecked();
      if (renderController_) {
        renderController_->setRenderQueueActive(checked);
      }
      forEachActiveSecondaryController(
        [checked](CompositionRenderController *controller) {
          controller->setRenderQueueActive(checked);
        });
    }
    if (autoFourUpAction_) {
      autoFourUpAction_->setText(fourUpAutoAssignButtonLabel());
      autoFourUpAction_->setChecked(autoAssignFourUpViews_);
    }
    syncRefiningStatusLabel();
  }

  void setPreviewOrbitMode(ArtifactCompositionEditor *owner, bool enabled) {
    Q_UNUSED(owner);
    if (enabled && isMaskNavigationLocked()) {
      if (previewOrbitAction_ && previewOrbitAction_->isChecked()) {
        const QSignalBlocker blocker(previewOrbitAction_);
        previewOrbitAction_->setChecked(false);
      }
      return;
    }
    if (previewOrbitMode_ == enabled) {
      return;
    }
    if (enabled) {
      previewOrbitSnapshots_.clear();
      forEachRenderController([this](CompositionRenderController *controller) {
        if (!controller) {
          return;
        }
        controller->setPreviewOrbitActive(true);
        PreviewOrbitSnapshot snapshot;
        snapshot.orientation = controller->viewportOrientationQuaternion();
        if (auto *renderer = controller->renderer()) {
          float panX = 0.0f;
          float panY = 0.0f;
          renderer->getPan(panX, panY);
          snapshot.pan = QPointF(panX, panY);
          snapshot.zoom = std::max(0.001f, renderer->getZoom());
        }
        for (const PaneState &pane : panes_) {
          if (pane.controller == controller && pane.view) {
            snapshot.navigation = pane.view->navigationSessionState();
            break;
          }
        }
        previewOrbitSnapshots_.insert(controller, snapshot);
      });
      previewOrbitMode_ = true;
    } else {
      for (auto it = previewOrbitSnapshots_.cbegin();
           it != previewOrbitSnapshots_.cend(); ++it) {
        if (!it.key()) {
          continue;
        }
        auto *controller = it.key();
        const PreviewOrbitSnapshot snapshot = it.value();
        controller->setPreviewOrbitActive(false);
        controller->setViewportOrientationQuaternion(snapshot.orientation);
        if (auto *renderer = controller->renderer()) {
          renderer->setZoom(snapshot.zoom);
          renderer->setPan(static_cast<float>(snapshot.pan.x()),
                           static_cast<float>(snapshot.pan.y()));
        }
        for (const PaneState &pane : panes_) {
          if (pane.controller == controller && pane.view) {
            pane.view->restoreNavigationSessionState(snapshot.navigation);
            break;
          }
        }
      }
      previewOrbitSnapshots_.clear();
      previewOrbitMode_ = false;
    }
    refreshViewportStateLabels();
    if (overlayView_) {
      overlayView_->update();
    }
  }

  void setViewportChannelDisplayMode(ArtifactCompositionEditor *owner,
                                     ViewportChannelDisplayMode mode) {
    Q_UNUSED(owner);
    // Channel inspection is independent of viewport navigation. Preserve the
    // current view-cube orientation, pan, and zoom while changing only the
    // displayed render component.
    viewportChannelDisplayMode_ = mode;
    forEachRenderController([mode](CompositionRenderController *controller) {
      controller->setViewportChannelDisplayMode(mode);
    });
    refreshViewportStateLabels();
  }

  bool saveRendererMultiChannelImage(ArtifactCompositionEditor *owner,
                                     const QString &filePath,
                                     const QString &format,
                                     const QString &dialogTitle) {
    if (!owner || !renderController_) {
      return false;
    }

    auto *renderer = renderController_->renderer();
    if (!renderer) {
      QMessageBox::warning(owner, dialogTitle, QStringLiteral("Renderer not available."));
      return false;
    }

    struct RendererStateGuard {
      ArtifactIRenderer *renderer = nullptr;
      bool previousMultiChannel = false;
      bool previousDepth = false;
      bool previousNormalX = false;
      bool previousNormalY = false;
      bool previousNormalZ = false;
      bool previousObjectId = false;

      ~RendererStateGuard() {
        if (!renderer) {
          return;
        }
        renderer->setChannelEnabled(ArtifactIRenderer::ChannelType::Depth, previousDepth);
        renderer->setChannelEnabled(ArtifactIRenderer::ChannelType::NormalX, previousNormalX);
        renderer->setChannelEnabled(ArtifactIRenderer::ChannelType::NormalY, previousNormalY);
        renderer->setChannelEnabled(ArtifactIRenderer::ChannelType::NormalZ, previousNormalZ);
        renderer->setChannelEnabled(ArtifactIRenderer::ChannelType::ObjectId, previousObjectId);
        renderer->setMultiChannelEnabled(previousMultiChannel);
      }
    } stateGuard{
        renderer, renderer->isMultiChannelEnabled(),
        renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::Depth),
        renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::NormalX),
        renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::NormalY),
        renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::NormalZ),
        renderer->isChannelEnabled(ArtifactIRenderer::ChannelType::ObjectId)};

    renderer->setMultiChannelEnabled(true);
    renderer->setChannelEnabled(ArtifactIRenderer::ChannelType::Depth, true);
    renderer->setChannelEnabled(ArtifactIRenderer::ChannelType::NormalX, true);
    renderer->setChannelEnabled(ArtifactIRenderer::ChannelType::NormalY, true);
    renderer->setChannelEnabled(ArtifactIRenderer::ChannelType::NormalZ, true);
    renderer->setChannelEnabled(ArtifactIRenderer::ChannelType::ObjectId, true);
    renderer->clear();
    if (auto comp = renderController_->composition()) {
      const auto pos = comp->framePosition();
      const auto &layers = comp->allLayerRef();
      for (const auto &layer : layers) {
        if (layer && layer->isVisible() && layer->isActiveAt(pos)) {
          layer->draw(renderer);
        }
      }
    }
    renderer->flush();

    ArtifactCore::MultiChannelImage multiFrame = renderer->readbackToMultiChannelImage();
    if (multiFrame.isEmpty()) {
      QMessageBox::warning(owner, dialogTitle,
                           QStringLiteral("Failed to capture multi-channel image."));
      return false;
    }

    ArtifactCore::ImageExportOptions exportOpts;
    exportOpts.format = format;
    ArtifactCore::ImageExporter exporter;
    auto result = exporter.writeMultiChannel(multiFrame, filePath, exportOpts);
    if (!result.success) {
      QMessageBox::warning(owner, dialogTitle,
                           QStringLiteral("Save failed: %1 - %2")
                               .arg(result.errorStage, result.errorMessage));
      return false;
    }

    QMessageBox::information(owner, dialogTitle,
                             QStringLiteral("保存しました:\n%1").arg(filePath));
    return true;
  }

  void saveViewportRenderOutput(ArtifactCompositionEditor *owner) {
    if (!owner || !renderController_) {
      return;
    }

    ArtifactScreenshotExportDialog dialog(owner);
    dialog.setWindowTitle(QStringLiteral("Viewport Render Output"));
    dialog.setFilePath(QStringLiteral("viewport_render.exr"));
    dialog.setFormat(QStringLiteral("exr"));
    dialog.setCaptureSource(ScreenshotCaptureSource::Renderer);
    dialog.setMultiChannelEnabled(true);
    if (dialog.exec() != QDialog::Accepted) {
      return;
    }

    const ScreenshotExportOptions options = dialog.options();
    auto *renderer = renderController_->renderer();
    if (!renderer) {
      QMessageBox::warning(owner, QStringLiteral("Viewport Render Output"),
                           QStringLiteral("Renderer not available."));
      return;
    }
    if (options.multiChannel) {
      saveRendererMultiChannelImage(owner, options.filePath, options.format,
                                    QStringLiteral("Viewport Render Output"));
      return;
    }

    saveRendererImageAsync(owner, renderer, options.filePath, options.format,
                           options.jpegQuality,
                           QStringLiteral("Viewport Render Output"));
  }

  void applyFourUpDefaultOrientations() {
    if (viewportLayoutMode_ != ViewportLayoutMode::FourUp) {
      return;
    }
    static constexpr std::array<ArtifactCore::ViewOrientationHotspot, 3>
        secondaryHotspots{ArtifactCore::ViewOrientationHotspot::Top,
                          ArtifactCore::ViewOrientationHotspot::Front,
                          ArtifactCore::ViewOrientationHotspot::Right};
    for (int i = 1; i < 4; ++i) {
      if (auto *paneState = pane(i);
          paneState && paneState->controller && paneState->visible) {
        paneState->controller->setViewportOrientation(secondaryHotspots[i - 1]);
      }
    }
    if (overlayView_) {
      overlayView_->update();
    }
  }

  QString fourUpAutoAssignButtonLabel() const {
    return autoAssignFourUpViews_
               ? QStringLiteral("Auto-Assign Four-Up Views: ON")
               : QStringLiteral("Auto-Assign Four-Up Views: OFF");
  }

  void setToolbarActionVisible(QAction *action, bool visible) {
    if (!topToolbar_ || !action) {
      return;
    }
    if (QWidget *widget = topToolbar_->widgetForAction(action)) {
      widget->setVisible(visible);
    }
    action->setVisible(visible);
  }

  void syncToolbarVisibility(bool hasComposition, bool hasLayers) {
    if (!topToolbar_ || !viewportLayoutButton_) {
      return;
    }

    const bool showEditingChrome = hasComposition;
    const bool showLayerChrome = hasComposition && hasLayers && layerChromeVisible_;

    viewportLayoutButton_->setVisible(true);
    setToolbarActionVisible(resetAction_, showEditingChrome);
    setToolbarActionVisible(zoomInAction_, showEditingChrome);
    setToolbarActionVisible(zoomOutAction_, showEditingChrome);
    setToolbarActionVisible(zoomFitAction_, showEditingChrome);
    setToolbarActionVisible(zoom100Action_, showEditingChrome);
    setToolbarActionVisible(editTextAction_, showLayerChrome);
    if (screenshotButton_) {
      screenshotButton_->setVisible(showEditingChrome);
    }
    if (viewportRenderOutputButton_) {
      viewportRenderOutputButton_->setVisible(showEditingChrome);
    }
    setToolbarActionVisible(compareAction_, showLayerChrome);
    setToolbarActionVisible(motionPathAction_, showLayerChrome);
    setToolbarActionVisible(effectHitboxAction_, showLayerChrome);
    if (toolModeButton_) {
      toolModeButton_->setVisible(showEditingChrome);
    }
    if (gizmoModeButton_) {
      gizmoModeButton_->setVisible(showLayerChrome);
    }
    if (pivotModeButton_) {
      pivotModeButton_->setVisible(showLayerChrome);
    }
    if (layerChromeAction_) {
      layerChromeAction_->setText(layerChromeButtonLabel());
      layerChromeAction_->setChecked(layerChromeVisible_);
      layerChromeAction_->setEnabled(hasComposition && hasLayers);
    }
    if (lockViewAction_) {
      lockViewAction_->setText(lockViewButtonLabel());
      lockViewAction_->setChecked(lockViewToSelection_);
      lockViewAction_->setEnabled(hasComposition && hasLayers);
    }
  }

  void toggleImmersiveMode(ArtifactCompositionEditor *owner, bool immersive) {
    if (!owner) {
      return;
    }
    immersiveMode_ = immersive;
    if (auto *topLevel = owner->window()) {
      if (immersive) {
        topLevel->showFullScreen();
      } else {
        topLevel->showNormal();
      }
    }
    if (immersiveAction_) {
      immersiveAction_->setChecked(immersive);
      immersiveAction_->setText(immersive ? QStringLiteral("Exit Immersive")
                                          : QStringLiteral("Immersive"));
    }
  }

  void toggleViewportToolboxes(ArtifactCompositionEditor *owner) {
    viewportToolboxesVisible_ = !viewportToolboxesVisible_;
    ArtifactCore::LayeredConfigStore::instance().setValue(
        QStringLiteral("Viewport/Hud/Visible"), viewportToolboxesVisible_);
    syncOverlayGeometry(owner);
  }

  bool saveRendererImageAsync(ArtifactCompositionEditor *owner,
                              ArtifactIRenderer *renderer,
                              const QString &filePath,
                              const QString &format,
                              int jpegQuality,
                              const QString &dialogTitle) {
    if (!owner || !renderer || filePath.isEmpty() || screenshotExportInProgress_) {
      return false;
    }

    screenshotExportInProgress_ = true;
    auto *progress = new QProgressDialog(
        QStringLiteral("Rendering and saving %1...").arg(QFileInfo(filePath).fileName()),
        QStringLiteral("Cancel"), 0, 0, owner);
    progress->setWindowTitle(dialogTitle);
    progress->setWindowModality(Qt::WindowModal);
    progress->setAutoClose(false);
    progress->setAutoReset(false);
    progress->show();

    QPointer<ArtifactCompositionEditor> safeOwner(owner);
    QPointer<QProgressDialog> safeProgress(progress);
    renderer->readbackToImageAsync(
        [this, safeOwner, safeProgress, filePath, format, jpegQuality,
         dialogTitle](const QImage &image) {
          if (!safeOwner) {
            return;
          }
          QMetaObject::invokeMethod(
              safeOwner,
              [this, safeOwner, safeProgress, filePath, format, jpegQuality,
               dialogTitle, image]() {
                const bool cancelled = !safeProgress || safeProgress->wasCanceled();
                if (safeProgress) {
                  safeProgress->close();
                  safeProgress->deleteLater();
                }
                screenshotExportInProgress_ = false;
                if (cancelled) {
                  return;
                }
                if (image.isNull()) {
                  QMessageBox::warning(
                      safeOwner, dialogTitle,
                      QStringLiteral("現在のフレームを取得できませんでした。\nStage: readback"));
                  return;
                }
                if (safeProgress) {
                  safeProgress->setLabelText(
                      QStringLiteral("Saving %1...").arg(QFileInfo(filePath).fileName()));
                }
                if (!saveScreenshotImage(image, filePath, format, jpegQuality)) {
                  QMessageBox::warning(
                      safeOwner, dialogTitle,
                      QStringLiteral("保存に失敗しました:\n%1\nStage: encode/write")
                          .arg(filePath));
                  return;
                }
                QMessageBox::information(
                    safeOwner, dialogTitle,
                    QStringLiteral("保存しました:\n%1").arg(filePath));
              },
              Qt::QueuedConnection);
        });
    return true;
  }

  bool saveQuickScreenshot(ArtifactCompositionEditor* owner) {
    if (!owner || !renderController_) {
      return false;
    }

    const QString selectedFilterDefault = QStringLiteral("PNG Image (*.png)");
    QString selectedFilter = selectedFilterDefault;
    const QString rawPath = QFileDialog::getSaveFileName(
        owner,
        QStringLiteral("スクリーンショットを保存"),
        QStringLiteral("composition_screenshot.png"),
        screenshotImageFilter(),
        &selectedFilter);
    if (rawPath.isEmpty()) {
      return false;
    }

    const QString filePath = ensureScreenshotSuffix(rawPath, selectedFilter);
    const QString suffix = QFileInfo(filePath).suffix().toLower();
    return saveRendererImageAsync(owner, renderController_->renderer(), filePath,
                                  suffix, 95, QStringLiteral("スクリーンショット"));
  }

  bool saveAdvancedScreenshot(ArtifactCompositionEditor* owner) {
    if (!owner || !renderController_) {
      return false;
    }

    const QString defaultPath = QStringLiteral("composition_screenshot.png");
    ArtifactScreenshotExportDialog dialog(owner);
    dialog.setFilePath(defaultPath);
    dialog.setFormat(QStringLiteral("png"));
    if (dialog.exec() != QDialog::Accepted) {
      return false;
    }

    const ScreenshotExportOptions options = dialog.options();

    const QString filePath = options.filePath;

    if (options.multiChannel) {
      return saveRendererMultiChannelImage(owner, filePath, options.format,
                                           QStringLiteral("Advanced Screenshot"));
    } else {
      if (options.captureSource == ScreenshotCaptureSource::WholeWindow) {
        const QImage screenshot = captureScreenshotForOptions(
            renderController_, owner, options.captureSource);
        if (screenshot.isNull()) {
          QMessageBox::warning(owner, QStringLiteral("Advanced Screenshot"),
                               QStringLiteral("現在のフレームを取得できませんでした。"));
          return false;
        }
        if (!saveScreenshotImage(screenshot, filePath, options.format, options.jpegQuality)) {
          QMessageBox::warning(owner, QStringLiteral("Advanced Screenshot"),
                               QStringLiteral("保存に失敗しました:\n%1").arg(filePath));
          return false;
        }
        QMessageBox::information(owner, QStringLiteral("Advanced Screenshot"),
                                 QStringLiteral("保存しました:\n%1").arg(filePath));
        return true;
      }
      return saveRendererImageAsync(owner, renderController_->renderer(), filePath,
                                    options.format, options.jpegQuality,
                                    QStringLiteral("Advanced Screenshot"));
    }
  }
};

ArtifactCompositionEditor::ArtifactCompositionEditor(QWidget *parent)
    : QWidget(parent), impl_(new Impl()) {
  QElapsedTimer ctorTimer;
  ctorTimer.start();
  setMinimumSize(0, 0);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setAutoFillBackground(true);
  impl_->viewportToolboxesVisible_ =
      ArtifactCore::LayeredConfigStore::instance().valueBool(
          QStringLiteral("Viewport/Hud/Visible"), true);

  const auto theme = ArtifactCore::currentDCCTheme();
  QPalette editorPalette = palette();
  editorPalette.setColor(QPalette::Window, QColor(theme.backgroundColor));
  editorPalette.setColor(QPalette::WindowText, QColor(theme.textColor));
  setPalette(editorPalette);

  if (auto *active = ArtifactActiveContextService::instance()) {
    active->setHandler(this);
  }

  auto *mainLayout = new QVBoxLayout(this);
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(0);

  impl_->renderController_ = new CompositionRenderController(this);
  impl_->textEditOverlay_ =
      new TextEditCaretOverlay(impl_->renderController_, this);
  impl_->textEditOverlay_->hide();
  impl_->textEditOverlay_->finishRequested = [this](bool discard) {
    if (impl_->renderController_) {
      impl_->renderController_->finishTextEditSession(discard);
    }
    if (impl_->textEditOverlay_) {
      impl_->textEditOverlay_->hide();
    }
  };
  impl_->panes_[0].controller = impl_->renderController_;
  for (int i = 1; i < ArtifactCompositionEditor::Impl::kViewportPaneCount; ++i) {
    impl_->panes_[i].controller = new CompositionRenderController(this);
  }
  {
    const QColor clear(28, 40, 56);
    impl_->forEachRenderController([&clear](CompositionRenderController *controller) {
      controller->setClearColor(
          {clear.redF(), clear.greenF(), clear.blueF(), 1.0f});
    });
  }
  if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
    const auto applySettings = [settings](CompositionRenderController *controller) {
      if (!controller) {
        return;
      }
      controller->setCompositionBackgroundMode(
          settings->compositionBackgroundMode());
      controller->setCheckerboardSize(
          settings->compositionCheckerboardSize());
      controller->setGridSettings(settings->compositionGridSettings());
      controller->setShowGrid(settings->compositionShowGrid());
      controller->setShowGuides(settings->compositionShowGuides());
      controller->setShowSafeMargins(
          settings->compositionShowSafeMargins());
      controller->setShowAnchorCenterOverlay(
          settings->compositionShowAnchorCenterOverlay());
      controller->setShowCameraFrustumOverlay(
          settings->compositionShowCameraFrustumOverlay());
      controller->setShowMotionPathOverlay(
          settings->compositionShowMotionPathOverlay());
      controller->setShowDensityHeatmapOverlay(
          settings->compositionShowDensityHeatmapOverlay());
      controller->setMagnifierEnabled(
          settings->accessibilityViewportMagnifierEnabled());
      controller->setMagnifierScale(
          settings->accessibilityViewportMagnifierScale());
      controller->setMagnifierFollowCursor(
          settings->accessibilityViewportMagnifierFollowCursor());
    };
    impl_->forEachRenderController(applySettings);
  }
  if (ArtifactCore::ArtifactAppSettings::instance()) {
    impl_->eventBusSubscriptions_.push_back(
        impl_->eventBus_.subscribe<ArtifactCore::AppSettingsChangedEvent>(
            [this](const ArtifactCore::AppSettingsChangedEvent&) {
              if (!impl_ || !impl_->renderController_) {
                return;
              }
              if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
                impl_->renderController_->setShowMotionPathOverlay(
                    settings->compositionShowMotionPathOverlay());
                impl_->forEachActiveSecondaryController(
                    [settings](CompositionRenderController *controller) {
                      controller->setShowMotionPathOverlay(
                          settings->compositionShowMotionPathOverlay());
                    });
                if (impl_->motionPathAction_) {
                  const QSignalBlocker blocker(impl_->motionPathAction_);
                  impl_->motionPathAction_->setChecked(
                      impl_->renderController_->isShowMotionPathOverlay());
                }
                impl_->renderController_->setMagnifierEnabled(
                    settings->accessibilityViewportMagnifierEnabled());
                impl_->renderController_->setMagnifierScale(
                    settings->accessibilityViewportMagnifierScale());
                impl_->renderController_->setMagnifierFollowCursor(
                    settings->accessibilityViewportMagnifierFollowCursor());
                impl_->forEachActiveSecondaryController(
                    [settings](CompositionRenderController *controller) {
                      controller->setMagnifierEnabled(
                          settings->accessibilityViewportMagnifierEnabled());
                      controller->setMagnifierScale(
                          settings->accessibilityViewportMagnifierScale());
                      controller->setMagnifierFollowCursor(
                          settings->accessibilityViewportMagnifierFollowCursor());
                    });
                if (impl_->compositionView_) {
                  updateAccessibleState(
                      impl_->compositionView_,
                      settings->accessibilityViewportMagnifierEnabled()
                          ? QStringLiteral("Edit and preview the active composition. "
                                           "Viewport magnifier on at %1x")
                                .arg(settings
                                         ->accessibilityViewportMagnifierScale())
                          : QStringLiteral("Edit and preview the active composition. "
                                           "Viewport magnifier off"));
                }
                impl_->renderController_->setShowDensityHeatmapOverlay(
                    settings->compositionShowDensityHeatmapOverlay());
                impl_->forEachActiveSecondaryController(
                    [settings](CompositionRenderController *controller) {
                      controller->setShowDensityHeatmapOverlay(
                          settings->compositionShowDensityHeatmapOverlay());
                    });
                if (impl_->densityHeatmapAction_) {
                  const QSignalBlocker blocker(impl_->densityHeatmapAction_);
                  impl_->densityHeatmapAction_->setChecked(
                      impl_->renderController_->isShowDensityHeatmapOverlay());
                }
                const auto gridSettings = settings->compositionGridSettings();
                const bool showGrid = settings->compositionShowGrid();
                impl_->renderController_->setGridSettings(gridSettings);
                impl_->renderController_->setShowGrid(showGrid);
                impl_->forEachActiveSecondaryController(
                    [gridSettings, showGrid](CompositionRenderController *controller) {
                      controller->setGridSettings(gridSettings);
                      controller->setShowGrid(showGrid);
                    });
              }
            }));
  }

  impl_->compositionView_ =
      new CompositionViewport(impl_->renderController_, this);
  impl_->panes_[0].view = impl_->compositionView_;
  for (int i = 1; i < ArtifactCompositionEditor::Impl::kViewportPaneCount; ++i) {
    impl_->panes_[i].view =
        new CompositionViewport(impl_->panes_[i].controller, this);
    impl_->panes_[i].view->hide();
  }
  impl_->viewportHost_ = new QWidget(this);
  impl_->viewportHost_->setObjectName(QStringLiteral("compositionViewportHost"));
  auto *viewportHostLayout = new QVBoxLayout(impl_->viewportHost_);
  viewportHostLayout->setContentsMargins(0, 0, 0, 0);
  viewportHostLayout->setSpacing(0);
  impl_->viewportRowsSplitter_ = new QSplitter(Qt::Vertical, impl_->viewportHost_);
  impl_->viewportRowsSplitter_->setObjectName(QStringLiteral("compositionViewportRowsSplitter"));
  impl_->viewportRowsSplitter_->setChildrenCollapsible(false);
  impl_->viewportTopSplitter_ = new QSplitter(Qt::Horizontal, impl_->viewportRowsSplitter_);
  impl_->viewportTopSplitter_->setObjectName(QStringLiteral("compositionViewportTopSplitter"));
  impl_->viewportTopSplitter_->setChildrenCollapsible(false);
  impl_->viewportBottomSplitter_ =
      new QSplitter(Qt::Horizontal, impl_->viewportRowsSplitter_);
  impl_->viewportBottomSplitter_->setObjectName(QStringLiteral("compositionViewportBottomSplitter"));
  impl_->viewportBottomSplitter_->setChildrenCollapsible(false);
  impl_->viewportTopSplitter_->addWidget(impl_->panes_[0].view);
  impl_->viewportTopSplitter_->addWidget(impl_->panes_[1].view);
  impl_->viewportBottomSplitter_->addWidget(impl_->panes_[2].view);
  impl_->viewportBottomSplitter_->addWidget(impl_->panes_[3].view);
  viewportHostLayout->addWidget(impl_->viewportRowsSplitter_);
  impl_->viewportShell_ = new QWidget(this);
  impl_->viewportShell_->setObjectName(QStringLiteral("compositionViewportShell"));
  impl_->viewportShellLayout_ = new QHBoxLayout(impl_->viewportShell_);
  impl_->viewportShellLayout_->setContentsMargins(0, 0, 0, 0);
  impl_->viewportShellLayout_->setSpacing(0);
  impl_->viewportShellLayout_->addWidget(impl_->viewportHost_, 1);
  impl_->viewportBottomSplitter_->hide();
  impl_->compositionView_->setResizeCallback([this]() {
    if (impl_) {
      impl_->syncOverlayGeometry(this);
    }
  });
  for (int i = 1; i < ArtifactCompositionEditor::Impl::kViewportPaneCount; ++i) {
    if (auto *view = impl_->panes_[i].view) {
      view->setResizeCallback([this]() {
        if (impl_) {
          impl_->syncOverlayGeometry(this);
        }
      });
    }
  }
  impl_->overlayView_ =
      new CompositionOverlayWidget(impl_->compositionView_, this);
  impl_->overlayView_->setActivePaneIndicatorProvider([this]() {
    if (!impl_) {
      return std::optional<std::pair<QRect, QString>>{};
    }
    return impl_->activePaneIndicator();
  });
  impl_->overlayView_->setNavigationFeedbackProvider([this]() {
    return impl_ ? impl_->activeNavigationFeedbackLabel() : QString{};
  });
  impl_->overlayView_->setPreviewBadgeProvider([this]() {
    return impl_ && impl_->previewOrbitMode_ ? QStringLiteral("Preview On")
                                             : QString{};
  });
  impl_->overlayView_->setResizeIndicatorProvider([this]() {
    return impl_ && impl_->activePaneResizePending();
  });
  for (int i = 0; i < ArtifactCompositionEditor::Impl::kViewportPaneCount; ++i) {
    if (auto *view = impl_->panes_[i].view) {
      view->setOverlayWidget(impl_->overlayView_);
      view->setViewportOrientationChangedCallback(
          [this](const QQuaternion &orientation) {
            if (impl_ && impl_->viewOrientationWidget_) {
              impl_->viewOrientationWidget_->setOrientationQuaternion(
                  orientation);
            }
          });
    }
  }
  impl_->overlayView_->hide();
  for (int i = 0; i < ArtifactCompositionEditor::Impl::kViewportPaneCount; ++i) {
    impl_->emptyStateOverlays_[i] = new EmptyCompositionOverlayWidget(
        this, [this]() {
          if (impl_) {
            impl_->openCreateCompositionDialog(this);
          }
        }, [this, i](const QStringList &paths) {
          if (!impl_ || i < 0 ||
              i >= ArtifactCompositionEditor::Impl::kViewportPaneCount) {
            return;
          }
          if (auto *view = impl_->panes_[i].view) {
            view->importDroppedPaths(paths);
          }
        });
    impl_->emptyStateOverlays_[i]->hide();
  }
  impl_->viewOrientationWidget_ = new ViewOrientationWidget(this);
  if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
    impl_->viewOrientationWidget_->setPresentation(
        settings->compositionViewNavigatorPresentation() == 1
            ? ViewOrientationWidget::Presentation::UnitySimple
            : ViewOrientationWidget::Presentation::MayaCube);
  }
  impl_->viewOrientationWidget_->setPresentationChangedCallback(
      [](const ViewOrientationWidget::Presentation presentation) {
        if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
          settings->setCompositionViewNavigatorPresentation(
              presentation == ViewOrientationWidget::Presentation::UnitySimple
                  ? 1
                  : 0);
        }
      });
  impl_->viewOrientationWidget_->setActivatedCallback(
      [this](int hotspotValue) {
        if (impl_) {
          const auto hotspot = static_cast<ArtifactCore::ViewOrientationHotspot>(
              hotspotValue);
          if (auto *controller = impl_->activeRenderController()) {
            controller->setViewportOrientation(hotspot);
            impl_->viewOrientationWidget_->setOrientationQuaternion(
                controller->viewportOrientationQuaternion());
            if (impl_->overlayView_) {
              impl_->overlayView_->update();
            }
          }
        }
      });
  impl_->viewOrientationWidget_->setOrbitChangedCallback(
      [this](const QQuaternion &orientation) {
        if (!impl_) {
          return;
        }
        impl_->pendingViewCubeOrientation_ = orientation;
        if (impl_->viewCubeUpdateQueued_) {
          return;
        }
        impl_->viewCubeUpdateQueued_ = true;
        QTimer::singleShot(0, this, [this]() {
          if (!impl_) {
            return;
          }
          impl_->viewCubeUpdateQueued_ = false;
          const auto pending = impl_->pendingViewCubeOrientation_;
          impl_->pendingViewCubeOrientation_.reset();
          if (!pending) {
            return;
          }
          if (auto *controller = impl_->activeRenderController()) {
            if (impl_->isMaskNavigationLocked()) {
              impl_->viewOrientationWidget_->setOrientationQuaternion(
                  controller->viewportOrientationQuaternion());
              return;
            }
            controller->setViewportOrientationQuaternion(*pending);
            if (impl_->overlayView_) {
              impl_->overlayView_->update();
            }
          }
        });
      });
  impl_->viewOrientationWidget_->show();
  for (int i = 0; i < ArtifactCompositionEditor::Impl::kViewportPaneCount; ++i) {
    if (auto *view = impl_->panes_[i].view) {
      view->setActivatedCallback([this, i]() {
        if (impl_) {
          impl_->setActivePane(this, i);
        }
      });
    }
  }

  // Top Toolbar
  impl_->topToolbar_ = new QToolBar(this);
  impl_->topToolbar_->setObjectName(QStringLiteral("compositionTopToolbar"));
  impl_->topToolbar_->setMovable(false);
  impl_->topToolbar_->setToolButtonStyle(Qt::ToolButtonTextOnly);
  impl_->topToolbar_->setIconSize(
      QSize(Accessibility::scaledSize(18), Accessibility::scaledSize(18)));
  impl_->topToolbar_->setFixedHeight(Accessibility::scaledSize(38));
  {
    QPalette pal = impl_->topToolbar_->palette();
    pal.setColor(QPalette::Window, QColor(theme.secondaryBackgroundColor));
    pal.setColor(QPalette::Button, QColor(theme.secondaryBackgroundColor));
    pal.setColor(QPalette::WindowText, QColor(theme.textColor));
    impl_->topToolbar_->setPalette(pal);
  }

  impl_->viewportLayoutButton_ = new ViewportLayoutButton(impl_->topToolbar_);
  impl_->viewportLayoutButton_->setText(impl_->viewportLayoutLabel());
  impl_->viewportLayoutButton_->setFixedWidth(Accessibility::scaledSize(72));
  impl_->viewportLayoutButton_->setAutoRaise(true);
  impl_->viewportLayoutButton_->setFocusPolicy(Qt::StrongFocus);
  impl_->viewportLayoutButton_->setToolButtonStyle(Qt::ToolButtonTextOnly);
  impl_->viewportLayoutButton_->setSizePolicy(QSizePolicy::Fixed,
                                               QSizePolicy::Preferred);
  impl_->viewportLayoutButton_->setToolTip(
      QStringLiteral("Cycle the viewport layout between 1, 2, and 4 views"));
  impl_->viewportLayoutButton_->setAccessibleName(
      QStringLiteral("Viewport layout"));
  impl_->viewportLayoutButton_->setAccessibleDescription(
      QStringLiteral("Cycle the viewport layout between one, two, and four views"));
  impl_->topToolbar_->addWidget(impl_->viewportLayoutButton_);
  impl_->topToolbar_->addSeparator();
  auto setViewportLayout = [this](ArtifactCompositionEditor::Impl::ViewportLayoutMode mode) {
    if (!impl_) {
      return;
    }
    impl_->viewportLayoutMode_ = mode;
    const quint64 layoutGeneration = ++impl_->viewportLayoutGeneration_;
    const qint64 deferredStartMs = QDateTime::currentMSecsSinceEpoch();
    const auto composition = impl_->renderController_
                                 ? impl_->renderController_->composition()
                                 : ArtifactCompositionPtr{};
    // Only active panes need a composition transition.  Updating all three
    // secondary render controllers on every layout change made Four-Up entry
    // pay the full renderer setup cost even for panes that were not visible.
    impl_->forEachActiveSecondaryController(
        [&composition](CompositionRenderController *controller) {
          controller->stop();
          controller->setComposition(composition);
        });
    impl_->applyViewportLayout();
    if (impl_->autoAssignFourUpViews_) {
      impl_->applyFourUpDefaultOrientations();
    }
    if (composition) {
      // Starting several renderer/controller pairs synchronously makes Four-Up
      // entry block the editor. Stagger secondary starts across event-loop
      // turns so the primary viewport remains responsive while they warm up.
      const int activeCount = impl_->activeViewportPaneCount();
      for (int i = 1; i < activeCount; ++i) {
        QTimer::singleShot((i - 1) * 16, this, [this, i, layoutGeneration,
                                                deferredStartMs]() {
          if (!impl_ || layoutGeneration != impl_->viewportLayoutGeneration_ ||
              i >= impl_->activeViewportPaneCount()) {
            return;
          }
          if (auto *paneState = impl_->pane(i);
              paneState && paneState->controller) {
            paneState->controller->start();
            qInfo() << "[CompositionEditor][ViewportLayout] deferred pane start"
                    << i << "latencyMs="
                    << (QDateTime::currentMSecsSinceEpoch() - deferredStartMs);
            if (paneState->view) {
              paneState->view->requestInitialFit();
            }
          }
        });
      }
    }
    impl_->syncOverlayGeometry(this);
  };
  impl_->viewportLayoutButton_->setActivatedCallback([this, setViewportLayout]() {
    if (!impl_) {
      return;
    }
    setViewportLayout(impl_->nextViewportLayoutMode());
  });

  impl_->compositionCleanupButton_ = new ViewportLayoutButton(impl_->topToolbar_);
  impl_->compositionCleanupButton_->setText(QStringLiteral("Cleanup"));
  impl_->compositionCleanupButton_->setAutoRaise(true);
  impl_->compositionCleanupButton_->setFocusPolicy(Qt::StrongFocus);
  impl_->compositionCleanupButton_->setToolButtonStyle(Qt::ToolButtonTextOnly);
  impl_->compositionCleanupButton_->setToolTip(
      QStringLiteral("Analyze composition spacing, edge margins, and near-center placement"));
  impl_->compositionCleanupButton_->setAccessibleName(
      QStringLiteral("Composition cleanup"));
  impl_->compositionCleanupButton_->setAccessibleDescription(
      QStringLiteral("Analyze composition spacing, edge margins, and near-center placement"));
  impl_->compositionCleanupButton_->setActivatedCallback([this]() {
    if (!impl_) {
      return;
    }
    showCompositionCleanupDialog(
        this, impl_->activeRenderController(), impl_->activeRenderController()
                  ? impl_->activeRenderController()->composition()
                  : ArtifactCompositionPtr{});
  });
  impl_->topToolbar_->addWidget(impl_->compositionCleanupButton_);

  auto *viewPresetMenu = new QMenu(this);
  polishEditorMenu(viewPresetMenu, this);
  auto *viewValuesHost = new QWidget(viewPresetMenu);
  viewValuesHost->setObjectName(QStringLiteral("compositionViewPresetValuesHost"));
  auto *viewValuesLayout = new QHBoxLayout(viewValuesHost);
  viewValuesLayout->setContentsMargins(10, 8, 10, 8);
  viewValuesLayout->setSpacing(6);
  auto *yawLabel = new QLabel(QStringLiteral("Yaw"), viewValuesHost);
  auto *yawSpin = new QDoubleSpinBox(viewValuesHost);
  yawSpin->setRange(-180.0, 180.0);
  yawSpin->setDecimals(1);
  yawSpin->setSingleStep(5.0);
  yawSpin->setFixedWidth(72);
  auto *pitchLabel = new QLabel(QStringLiteral("Pitch"), viewValuesHost);
  auto *pitchSpin = new QDoubleSpinBox(viewValuesHost);
  pitchSpin->setRange(-180.0, 180.0);
  pitchSpin->setDecimals(1);
  pitchSpin->setSingleStep(5.0);
  pitchSpin->setFixedWidth(72);
  auto *zoomLabel = new QLabel(QStringLiteral("Zoom"), viewValuesHost);
  auto *zoomSpin = new QDoubleSpinBox(viewValuesHost);
  zoomSpin->setRange(0.05, 64.0);
  zoomSpin->setDecimals(2);
  zoomSpin->setSingleStep(0.25);
  zoomSpin->setFixedWidth(72);
  auto *syncViewButton = new QPushButton(QStringLiteral("Sync"), viewValuesHost);
  auto *applyViewButton = new QPushButton(QStringLiteral("Apply"), viewValuesHost);
  viewValuesLayout->addWidget(yawLabel);
  viewValuesLayout->addWidget(yawSpin);
  viewValuesLayout->addWidget(pitchLabel);
  viewValuesLayout->addWidget(pitchSpin);
  viewValuesLayout->addWidget(zoomLabel);
  viewValuesLayout->addWidget(zoomSpin);
  viewValuesLayout->addWidget(syncViewButton);
  viewValuesLayout->addWidget(applyViewButton);
  auto *viewValuesAction = new QWidgetAction(viewPresetMenu);
  viewValuesAction->setDefaultWidget(viewValuesHost);
  viewPresetMenu->addAction(viewValuesAction);
  viewPresetMenu->addSeparator();
  const auto syncViewValueEditors = [this, yawSpin, pitchSpin, zoomSpin]() {
    if (!impl_) {
      return;
    }
    if (auto *controller = impl_->activeRenderController()) {
      const QVector3D euler =
          controller->viewportOrientationQuaternion().toEulerAngles();
      const QSignalBlocker yawBlocker(yawSpin);
      const QSignalBlocker pitchBlocker(pitchSpin);
      const QSignalBlocker zoomBlocker(zoomSpin);
      yawSpin->setValue(euler.y());
      pitchSpin->setValue(euler.x());
      zoomSpin->setValue(controller->renderer()
                             ? static_cast<double>(controller->renderer()->getZoom())
                             : 1.0);
    }
  };
  QObject::connect(syncViewButton, &QPushButton::clicked, this,
                   [syncViewValueEditors]() { syncViewValueEditors(); });
  QObject::connect(applyViewButton, &QPushButton::clicked, this,
                   [this, yawSpin, pitchSpin, zoomSpin]() {
                     if (!impl_) {
                       return;
                     }
                     if (auto *controller = impl_->activeRenderController()) {
                       controller->setViewportOrientationQuaternion(
                           QQuaternion::fromEulerAngles(
                               static_cast<float>(pitchSpin->value()),
                               static_cast<float>(yawSpin->value()), 0.0f));
                       if (auto *renderer = controller->renderer()) {
                         renderer->setZoom(static_cast<float>(zoomSpin->value()));
                       }
                       controller->markRenderDirty();
                       if (impl_->viewOrientationWidget_) {
                         impl_->viewOrientationWidget_->setOrientationQuaternion(
                             controller->viewportOrientationQuaternion());
                       }
                       if (impl_->overlayView_) {
                         impl_->overlayView_->update();
                       }
                     }
                   });
  QAction *frameSelectedAct =
      viewPresetMenu->addAction(QStringLiteral("Frame Selected"));
  frameSelectedAct->setToolTip(
      QStringLiteral("Focus the active viewport on the selected layer"));
  QObject::connect(frameSelectedAct, &QAction::triggered, this, [this]() {
    if (!impl_) {
      return;
    }
    if (auto *controller = impl_->activeRenderController()) {
      controller->focusSelectedLayer();
      controller->setInfoOverlayText(QStringLiteral("Frame Selected"),
                                     impl_->activePaneViewLabel());
    }
  });
  QAction *frameAllAct = viewPresetMenu->addAction(QStringLiteral("Frame All"));
  frameAllAct->setToolTip(
      QStringLiteral("Reset the active viewport to the full composition view"));
  QObject::connect(frameAllAct, &QAction::triggered, this, [this]() {
    if (!impl_) {
      return;
    }
    if (auto *controller = impl_->activeRenderController()) {
      controller->resetView();
      controller->setInfoOverlayText(QStringLiteral("Frame All"),
                                     impl_->activePaneViewLabel());
    }
  });
  viewPresetMenu->addSeparator();
  const auto addViewPresetAction =
      [this, viewPresetMenu](const QString &text,
                             ArtifactCore::ViewOrientationHotspot hotspot) {
        QAction *action = viewPresetMenu->addAction(text);
        QObject::connect(action, &QAction::triggered, this, [this, hotspot]() {
          if (!impl_) {
            return;
          }
          if (auto *controller = impl_->activeRenderController()) {
            controller->setViewportOrientation(hotspot);
            if (impl_->viewOrientationWidget_) {
              impl_->viewOrientationWidget_->setOrientationQuaternion(
                  controller->viewportOrientationQuaternion());
            }
            if (impl_->overlayView_) {
              impl_->overlayView_->update();
            }
          }
        });
        return action;
      };
  addViewPresetAction(QStringLiteral("Front"), ArtifactCore::ViewOrientationHotspot::Front);
  addViewPresetAction(QStringLiteral("Back"), ArtifactCore::ViewOrientationHotspot::Back);
  addViewPresetAction(QStringLiteral("Left"), ArtifactCore::ViewOrientationHotspot::Left);
  addViewPresetAction(QStringLiteral("Right"), ArtifactCore::ViewOrientationHotspot::Right);
  addViewPresetAction(QStringLiteral("Top"), ArtifactCore::ViewOrientationHotspot::Top);
  addViewPresetAction(QStringLiteral("Bottom"), ArtifactCore::ViewOrientationHotspot::Bottom);
  viewPresetMenu->addSeparator();
  QAction *quadAssignAct =
      viewPresetMenu->addAction(QStringLiteral("Apply Four-Up Preset"));
  QAction *autoQuadAssignAct =
      viewPresetMenu->addAction(QStringLiteral("Auto-Assign Four-Up Views"));
  autoQuadAssignAct->setCheckable(true);
  autoQuadAssignAct->setChecked(impl_->autoAssignFourUpViews_);
  autoQuadAssignAct->setToolTip(
      QStringLiteral("Automatically apply Top / Front / Right when Four-Up layout is enabled"));
  impl_->autoFourUpAction_ = autoQuadAssignAct;
  QObject::connect(quadAssignAct, &QAction::triggered, this, [this]() {
    if (!impl_) {
      return;
    }
    impl_->applyFourUpDefaultOrientations();
    impl_->syncOverlayGeometry(this);
  });
  QObject::connect(autoQuadAssignAct, &QAction::toggled, this, [this](bool checked) {
    if (!impl_) {
      return;
    }
    impl_->autoAssignFourUpViews_ = checked;
    if (checked && impl_->viewportLayoutMode_ ==
                       ArtifactCompositionEditor::Impl::ViewportLayoutMode::FourUp) {
      impl_->applyFourUpDefaultOrientations();
    }
     this->refreshEnabledState();
  });
  impl_->viewPresetButton_ = new QToolButton(impl_->topToolbar_);
  impl_->viewPresetButton_->setText(QStringLiteral("View"));
  impl_->viewPresetButton_->setMenu(viewPresetMenu);
  impl_->viewPresetButton_->setPopupMode(QToolButton::InstantPopup);
  impl_->viewPresetButton_->setToolButtonStyle(Qt::ToolButtonTextOnly);
  impl_->viewPresetButton_->setToolTip(
      QStringLiteral("Viewport orientation presets"));
  impl_->viewPresetButton_->setAccessibleName(QStringLiteral("View preset"));
  impl_->viewPresetButton_->setAccessibleDescription(QStringLiteral("Choose a viewport orientation preset"));
  QObject::connect(viewPresetMenu, &QMenu::aboutToShow, this,
                   [syncViewValueEditors]() { syncViewValueEditors(); });
  impl_->topToolbar_->addWidget(impl_->viewPresetButton_);
  impl_->viewportBookmarkButton_ = new QToolButton(impl_->topToolbar_);
  impl_->viewportBookmarkButton_->setText(QStringLiteral("Bookmark"));
  impl_->viewportBookmarkButton_->setIcon(QIcon(resolveIconPath("Studio/viewmenu_bookmarks.svg")));
  impl_->viewportBookmarkButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  impl_->viewportBookmarkButton_->setToolTip(
      QStringLiteral("Open the Camera ブックマーク menu from the main View menu"));
  impl_->viewportBookmarkButton_->setAccessibleName(QStringLiteral("Viewport bookmarks"));
  impl_->viewportBookmarkButton_->setAccessibleDescription(QStringLiteral("Open saved viewport camera bookmarks"));
  QObject::connect(impl_->viewportBookmarkButton_, &QToolButton::clicked, this,
                   [this]() {
                      if (!impl_) {
                        return;
                      }
                      auto *hostWindow = this->window();
                      QMenu *bookmarkMenu = nullptr;
                      if (hostWindow) {
                        if (auto *namedMenu = hostWindow->findChild<QMenu *>(
                                QStringLiteral("viewportBookmarkMenu"))) {
                          bookmarkMenu = namedMenu;
                        } else {
                          const auto menus = hostWindow->findChildren<QMenu *>();
                          for (QMenu *menu : menus) {
                            if (menu && menu->title().contains(QStringLiteral("Camera ブックマーク"))) {
                              bookmarkMenu = menu;
                              break;
                            }
                          }
                        }
                      }
                      if (!bookmarkMenu) {
                       return;
                     }
                     bookmarkMenu->popup(
                         impl_->viewportBookmarkButton_->mapToGlobal(
                             QPoint(0, impl_->viewportBookmarkButton_->height())));
                   });
  impl_->topToolbar_->addWidget(impl_->viewportBookmarkButton_);
  const auto applyViewPreset =
      [this](ArtifactCore::ViewOrientationHotspot hotspot) {
        if (!impl_) {
          return;
        }
        if (auto *controller = impl_->activeRenderController()) {
          controller->setViewportOrientation(hotspot);
          if (impl_->viewOrientationWidget_) {
            impl_->viewOrientationWidget_->setOrientationQuaternion(
                controller->viewportOrientationQuaternion());
          }
          if (impl_->overlayView_) {
            impl_->overlayView_->update();
          }
          impl_->refreshViewportStateLabels();
        }
      };
  impl_->topToolbar_->addSeparator();

  const auto addQuickViewPresetButton =
      [this, applyViewPreset](const QString &text,
                              ArtifactCore::ViewOrientationHotspot hotspot) {
        QAction *action = impl_->topToolbar_->addAction(text);
        action->setToolTip(QStringLiteral("Quick preset: %1 view").arg(text));
        QObject::connect(action, &QAction::triggered, this,
                         [applyViewPreset, hotspot]() { applyViewPreset(hotspot); });
        return action;
      };
  addQuickViewPresetButton(QStringLiteral("Front"),
                           ArtifactCore::ViewOrientationHotspot::Front);
  addQuickViewPresetButton(QStringLiteral("Top"),
                           ArtifactCore::ViewOrientationHotspot::Top);
  addQuickViewPresetButton(QStringLiteral("Right"),
                           ArtifactCore::ViewOrientationHotspot::Right);
  addQuickViewPresetButton(QStringLiteral("Back"),
                           ArtifactCore::ViewOrientationHotspot::Back);
  addQuickViewPresetButton(QStringLiteral("Left"),
                           ArtifactCore::ViewOrientationHotspot::Left);
  addQuickViewPresetButton(QStringLiteral("Bottom"),
                           ArtifactCore::ViewOrientationHotspot::Bottom);
  impl_->renderSuspendAction_ =
      impl_->topToolbar_->addAction(QStringLiteral("Render Hold Off"));
  impl_->renderSuspendAction_->setCheckable(true);
  impl_->renderSuspendAction_->setChecked(false);
  impl_->renderSuspendAction_->setToolTip(
      QStringLiteral("Suspend viewport cache invalidation"));
  QObject::connect(impl_->renderSuspendAction_, &QAction::toggled, this,
                   [this](bool checked) {
                     if (!impl_) {
                       return;
                     }
                     impl_->renderSuspendAction_->setChecked(checked);
                     impl_->refreshViewportStateLabels();
                   });
  impl_->previewOrbitAction_ = impl_->topToolbar_->addAction(QStringLiteral("Preview Off"));
  impl_->previewOrbitAction_->setCheckable(true);
  impl_->previewOrbitAction_->setChecked(false);
  impl_->previewOrbitAction_->setToolTip(
      QStringLiteral("Temporary view-only navigation session"));
  QObject::connect(impl_->previewOrbitAction_, &QAction::toggled, this,
                   [this](bool checked) {
                     if (!impl_) {
                       return;
                     }
                     impl_->setPreviewOrbitMode(this, checked);
                   });
  impl_->vectorScopeAction_ = impl_->topToolbar_->addAction(QStringLiteral("Vectorscope"));
  impl_->vectorScopeAction_->setToolTip(
      QStringLiteral("Show a vectorscope following the current composition preview frame"));
  QObject::connect(impl_->vectorScopeAction_, &QAction::triggered, this,
                   [this]() {
                     if (!impl_) {
                       return;
                     }
                     if (impl_->vectorScopeDialog_) {
                       impl_->vectorScopeDialog_->raise();
                       impl_->vectorScopeDialog_->activateWindow();
                       return;
                     }
                     auto *dialog = new QDialog(this);
                     dialog->setAttribute(Qt::WA_DeleteOnClose);
                     dialog->setWindowTitle(QStringLiteral("Preview Scopes"));
                     dialog->resize(360, 380);
                     auto *layout = new QVBoxLayout(dialog);
                     auto *tabs = new QTabWidget(dialog);
                     auto *vectorScope = new ArtifactWidgets::VectorScopeWidget(tabs);
                     vectorScope->setMode(ArtifactWidgets::VectorScopeMode::Standard);
                     auto *waveformScope = new ArtifactWidgets::WaveformScopeWidget(tabs);
                     waveformScope->setMode(ArtifactWidgets::WaveformMode::Luma);
                     auto *paradeScope = new ArtifactWidgets::ParadeScopeWidget(tabs);
                     paradeScope->setMode(ArtifactWidgets::ParadeMode::RGB);
                     auto *histogramWidget = new ArtifactWidgets::HistogramWidget(tabs);
                     histogramWidget->setMode(ArtifactWidgets::HistogramMode::Combined);
                     histogramWidget->setLogScale(true);
                     tabs->addTab(vectorScope, QStringLiteral("Vectorscope"));
                     tabs->addTab(waveformScope, QStringLiteral("Waveform"));
                     tabs->addTab(paradeScope, QStringLiteral("RGB Parade"));
                     tabs->addTab(histogramWidget, QStringLiteral("Histogram"));
                     layout->addWidget(tabs);
                     auto *timer = new QTimer(dialog);
                     QPointer<QDialog> dialogGuard(dialog);
                     QPointer<ArtifactWidgets::VectorScopeWidget> vectorGuard(vectorScope);
                     QPointer<ArtifactWidgets::WaveformScopeWidget> waveformGuard(waveformScope);
                     QPointer<ArtifactWidgets::ParadeScopeWidget> paradeGuard(paradeScope);
                     QPointer<ArtifactWidgets::HistogramWidget> histogramGuard(histogramWidget);
                     auto requestScopeFrame =
                         [this, dialogGuard, vectorGuard, waveformGuard, paradeGuard,
                          histogramGuard]() {
                           if (!impl_ || !impl_->renderController_ || !dialogGuard ||
                               !vectorGuard || !waveformGuard || !paradeGuard ||
                               !histogramGuard ||
                               dialogGuard->property("scopeReadbackPending").toBool()) {
                             return;
                           }
                           const quint64 frameSerial =
                               impl_->renderController_->currentFrameSerial();
                           if (frameSerial != 0 &&
                               dialogGuard->property("scopeFrameSerial").toULongLong() ==
                                   frameSerial) {
                             return;
                           }
                           dialogGuard->setProperty("scopeReadbackPending", true);
                           const bool accepted =
                               impl_->renderController_->requestCurrentFrameImageAsync(
                                   [dialogGuard, vectorGuard, waveformGuard, paradeGuard,
                                    histogramGuard](QImage frame,
                                                    quint64 completedSerial) mutable {
                                     if (!dialogGuard) {
                                       return;
                                     }
                                     QMetaObject::invokeMethod(
                                         dialogGuard.data(),
                                         [dialogGuard, vectorGuard, waveformGuard,
                                          paradeGuard, histogramGuard,
                                          frame = std::move(frame),
                                          completedSerial]() mutable {
                                           if (!dialogGuard) {
                                             return;
                                           }
                                           dialogGuard->setProperty(
                                               "scopeReadbackPending", false);
                                           if (frame.isNull() || !vectorGuard ||
                                               !waveformGuard || !paradeGuard ||
                                               !histogramGuard) {
                                             return;
                                           }
                                           dialogGuard->setProperty(
                                               "scopeFrameSerial", completedSerial);
                                           vectorGuard->updateFrame(frame);
                                           waveformGuard->updateFrame(frame);
                                           paradeGuard->updateFrame(frame);
                                           histogramGuard->updateFrame(frame);
                                         },
                                         Qt::QueuedConnection);
                                   });
                           if (!accepted && dialogGuard) {
                             dialogGuard->setProperty("scopeReadbackPending", false);
                           }
                         };
                     QObject::connect(timer, &QTimer::timeout, dialog,
                                      requestScopeFrame);
                     QObject::connect(dialog, &QDialog::finished, this,
                                      [this]() {
                                        if (impl_) {
                                          impl_->vectorScopeDialog_.clear();
                                        }
                                      });
                     impl_->vectorScopeDialog_ = dialog;
                     dialog->show();
                     timer->start(150);
                     requestScopeFrame();
                   });
  impl_->topToolbar_->addSeparator();

  impl_->resetAction_ = impl_->topToolbar_->addAction("Reset");
  impl_->topToolbar_->addSeparator();
  impl_->zoomInAction_ = impl_->topToolbar_->addAction("Zoom+");
  impl_->zoomOutAction_ = impl_->topToolbar_->addAction("Zoom-");
  impl_->zoomFitAction_ = impl_->topToolbar_->addAction("Fill");
  impl_->zoom100Action_ = impl_->topToolbar_->addAction("100%");
  impl_->editTextAction_ = impl_->topToolbar_->addAction("Edit Text");
  impl_->editTextAction_->setToolTip(QStringLiteral("Edit current text layer"));
  impl_->editTextAction_->setShortcut(ArtifactCore::ShortcutBindings::instance().shortcut(
      ArtifactCore::ShortcutId::LayerRename));

  auto* screenshotMenu = new QMenu(this);
  polishEditorMenu(screenshotMenu, this);
  impl_->quickScreenshotAction_ = screenshotMenu->addAction(QStringLiteral("Quick Screenshot"));
  impl_->quickScreenshotAction_->setToolTip(
      QStringLiteral("Save the current composition view with minimal options"));
  impl_->advancedScreenshotAction_ = screenshotMenu->addAction(QStringLiteral("Advanced Screenshot..."));
  impl_->advancedScreenshotAction_->setToolTip(
      QStringLiteral("Open the custom screenshot dialog"));
  screenshotMenu->addSeparator();
  impl_->viewportRenderOutputAction_ =
      screenshotMenu->addAction(QStringLiteral("Viewport Render Output..."));
  impl_->viewportRenderOutputAction_->setToolTip(
      QStringLiteral("Save the rendered viewport frame through the renderer pipeline\n"
                     "Supports single-frame export and multi-channel EXR"));
  impl_->viewportRenderOutputAction_->setShortcut(
      QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_S));
  impl_->viewportRenderOutputAction_->setShortcutContext(Qt::WidgetWithChildrenShortcut);
  impl_->screenshotButton_ = new QToolButton(impl_->topToolbar_);
  impl_->screenshotButton_->setText(QStringLiteral("Screenshot"));
  impl_->screenshotButton_->setMenu(screenshotMenu);
  impl_->screenshotButton_->setPopupMode(QToolButton::InstantPopup);
  impl_->screenshotButton_->setAccessibleName(QStringLiteral("Screenshot"));
  impl_->screenshotButton_->setAccessibleDescription(QStringLiteral("Choose a composition screenshot action"));
  impl_->topToolbar_->addWidget(impl_->screenshotButton_);
  impl_->viewportRenderOutputButton_ = new QToolButton(impl_->topToolbar_);
  impl_->viewportRenderOutputButton_->setText(QStringLiteral("Render Output"));
  impl_->viewportRenderOutputButton_->setToolTip(
      QStringLiteral("Open the viewport render output export dialog"));
  impl_->viewportRenderOutputButton_->setAccessibleName(QStringLiteral("Render output"));
  impl_->viewportRenderOutputButton_->setAccessibleDescription(
      QStringLiteral("Open the viewport render output export dialog"));
  QObject::connect(impl_->viewportRenderOutputButton_, &QToolButton::clicked, this,
                   [this]() {
                     if (impl_) {
                       impl_->saveViewportRenderOutput(this);
                     }
                   });
  impl_->topToolbar_->addWidget(impl_->viewportRenderOutputButton_);

  impl_->compareAction_ = impl_->topToolbar_->addAction("A/B");
  impl_->compareAction_->setToolTip(
      QStringLiteral("Open the A/B compare surface in Contents Viewer"));
  impl_->compareAction_->setShortcut(
      QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_B));

  impl_->motionPathAction_ = impl_->topToolbar_->addAction("Motion Path");
  impl_->motionPathAction_->setCheckable(true);
  impl_->motionPathAction_->setToolTip(
      QStringLiteral("Show the selected layer's motion path. In Front view, "
                     "Ctrl+Alt-drag a 2D path key to sculpt nearby keys."));
  impl_->motionPathAction_->setShortcut(
      QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_M));
  impl_->effectHitboxAction_ = impl_->topToolbar_->addAction("Hitbox");
  impl_->effectHitboxAction_->setCheckable(true);
  impl_->effectHitboxAction_->setToolTip(
      QStringLiteral("Show selected layer bounds, masks, and matte source hitboxes"));
  impl_->effectHitboxAction_->setShortcut(
      QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_H));

  auto *toolMenu = new QMenu(this);
  polishEditorMenu(toolMenu, this);
  auto *toolGroup = new QActionGroup(this);
  toolGroup->setExclusive(true);
  const auto addToolAction = [&](const QString &text, const QString &iconName,
                                 ToolType toolType, bool checked) {
    QAction *action = toolMenu->addAction(loadIconWithFallback(iconName), text);
    action->setCheckable(true);
    action->setChecked(checked);
    if (toolType == ToolType::Pen) {
      action->setToolTip(QStringLiteral("Enter Mask editing; Roto fields appear in property panels where supported."));
    } else if (toolType == ToolType::Shape) {
      action->setToolTip(QStringLiteral("Enter Shape modeling; edit vertices and paths directly in the viewport."));
    } else if (toolType == ToolType::AnchorPoint) {
      action->setToolTip(QStringLiteral("Enter Anchor editing; drag the anchor point directly in the viewport."));
    }
    toolGroup->addAction(action);
    connect(action, &QAction::triggered, this,
            [this, toolType, text, iconName]() {
      if (auto *toolManager =
              ArtifactApplicationManager::instance()
                  ? ArtifactApplicationManager::instance()->toolManager()
                  : nullptr) {
        toolManager->setActiveTool(toolType);
      }
      impl_->forceFrontForPlanarEditingTool(toolType);
      if (toolType == ToolType::Pen && impl_->renderController_) {
        impl_->showMaskEditingGuides();
        impl_->renderController_->markRenderDirty();
      }
      if (impl_->toolModeButton_) {
        impl_->toolModeButton_->setText(text);
        impl_->toolModeButton_->setIcon(loadIconWithFallback(iconName));
      }
      impl_->syncToolLabel(this);
    });
  };
  addToolAction(QStringLiteral("Select"),
                QStringLiteral("Studio/toolbar_tool_select.svg"),
                ToolType::Selection, true);
  addToolAction(QStringLiteral("Hand"),
                QStringLiteral("Studio/toolbar_tool_hand.svg"), ToolType::Hand,
                false);
  addToolAction(QStringLiteral("Mask"),
                QStringLiteral("Studio/toolbar_tool_pen.svg"), ToolType::Pen,
                false);
  addToolAction(QStringLiteral("Shape"),
                QStringLiteral("Studio/toolbar_tool_shape.svg"), ToolType::Shape,
                false);
  addToolAction(QStringLiteral("Anchor"),
                QStringLiteral("Studio/toolbar_tool_anchor.svg"),
                ToolType::AnchorPoint, false);
  impl_->workspaceModeButton_ = new ViewportLayoutButton(impl_->topToolbar_);
  impl_->workspaceModeButton_->setObjectName(QStringLiteral("compositionWorkspaceModeButton"));
  impl_->workspaceModeButton_->setText(QStringLiteral("Animate"));
  impl_->workspaceModeButton_->setFocusPolicy(Qt::StrongFocus);
  impl_->workspaceModeButton_->setToolButtonStyle(Qt::ToolButtonTextOnly);
  impl_->workspaceModeButton_->setToolTip(
      QStringLiteral("Animate: AE-style transform and timeline editing. Click to switch to Design."));
  impl_->workspaceModeButton_->setAccessibleName(
      QStringLiteral("Viewport workspace mode"));
  impl_->workspaceModeButton_->setAccessibleDescription(
      QStringLiteral("Switch between Animate and Design editing modes"));
  impl_->workspaceModeButton_->setActivatedCallback([this]() {
    if (!impl_ || !impl_->workspaceModeButton_) {
      return;
    }
    const bool enterDesign =
        impl_->workspaceMode_ == ArtifactCompositionEditor::Impl::WorkspaceMode::Animate;
    impl_->workspaceMode_ = enterDesign
                                ? ArtifactCompositionEditor::Impl::WorkspaceMode::Design
                                : ArtifactCompositionEditor::Impl::WorkspaceMode::Animate;
    const QString modeName = enterDesign ? QStringLiteral("Design")
                                         : QStringLiteral("Animate");
    impl_->workspaceModeButton_->setText(modeName);
    impl_->workspaceModeButton_->setToolTip(
        enterDesign
            ? QStringLiteral("Design: Figma-style structure and layout editing. Click to switch to Animate.")
            : QStringLiteral("Animate: AE-style transform and timeline editing. Click to switch to Design."));
    updateAccessibleState(
        impl_->workspaceModeButton_,
        QStringLiteral("Current workspace mode: %1. Activate to switch modes.")
            .arg(modeName));
    setProperty("artifactWorkspaceMode", modeName);
    for (auto &pane : impl_->panes_) {
      if (pane.view) {
        pane.view->setProperty("artifactWorkspaceMode", modeName);
      }
      if (pane.controller) {
        pane.controller->setInfoOverlayText(
            modeName,
            enterDesign ? QStringLiteral("Layout and structure editing")
                        : QStringLiteral("Transform and timeline editing"));
      }
    }
    impl_->refreshViewportStateLabels();
  });
  setProperty("artifactWorkspaceMode", QStringLiteral("Animate"));
  for (auto &pane : impl_->panes_) {
    if (pane.view) {
      pane.view->setProperty("artifactWorkspaceMode", QStringLiteral("Animate"));
    }
  }
  impl_->topToolbar_->addWidget(impl_->workspaceModeButton_);

  impl_->toolModeButton_ = new QToolButton(impl_->topToolbar_);
  impl_->toolModeButton_->setText(QStringLiteral("Select"));
  impl_->toolModeButton_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/toolbar_tool_select.svg")));
  impl_->toolModeButton_->setToolButtonStyle(Qt::ToolButtonIconOnly);
  impl_->toolModeButton_->setMenu(toolMenu);
  impl_->toolModeButton_->setPopupMode(QToolButton::InstantPopup);
  impl_->toolModeButton_->setToolTip(QStringLiteral("Select current editing tool. Mask opens mask editing. Anchor opens pivot editing."));
  impl_->toolModeButton_->setAccessibleName(QStringLiteral("Editing tool"));
  impl_->toolModeButton_->setAccessibleDescription(QStringLiteral("Choose the current composition editing tool"));
  impl_->topToolbar_->addWidget(impl_->toolModeButton_);

  // Tracker is a peer editing surface. The Composition Viewport only owns the
  // on-canvas geometry supplied by the active TrackPoint tool; session state,
  // analysis, quality review, and result application live in this panel.
  impl_->trackerPanel_ = new QFrame(this);
  impl_->trackerPanel_->setObjectName(QStringLiteral("compositionTrackerPanel"));
  impl_->trackerPanel_->setFrameShape(QFrame::NoFrame);
  impl_->trackerPanel_->setAutoFillBackground(true);
  impl_->trackerPanel_->setMinimumWidth(300);
  impl_->trackerPanel_->setSizePolicy(QSizePolicy::Preferred,
                                      QSizePolicy::Expanding);
  QPalette trackerPanelPalette = impl_->trackerPanel_->palette();
  trackerPanelPalette.setColor(QPalette::Window,
                               trackerPanelPalette.color(QPalette::Base));
  impl_->trackerPanel_->setPalette(trackerPanelPalette);
  auto *trackerPanelLayout = new QVBoxLayout(impl_->trackerPanel_);
  trackerPanelLayout->setContentsMargins(14, 12, 14, 12);
  trackerPanelLayout->setSpacing(8);

  const auto makePanelButton = [this](QLayout *layout, const QString &text,
                                      const QString &tooltip,
                                      std::function<void()> callback) {
    auto *button = new ViewportLayoutButton(impl_->trackerPanel_);
    button->setText(text);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::NoFocus);
    button->setToolTip(tooltip);
    button->setActivatedCallback(
        [this, callback = std::move(callback)]() mutable {
          if (callback) {
            callback();
          }
          if (impl_) {
            impl_->refreshTrackerPanel();
          }
        });
    layout->addWidget(button);
    return button;
  };
  const auto makeSectionLabel = [this, trackerPanelLayout](const QString &text) {
    auto *line = new QFrame(impl_->trackerPanel_);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Plain);
    trackerPanelLayout->addWidget(line);
    auto *label = new QLabel(text, impl_->trackerPanel_);
    QFont font = label->font();
    font.setBold(true);
    label->setFont(font);
    trackerPanelLayout->addWidget(label);
  };

  auto *sessionRow = new QHBoxLayout();
  sessionRow->setSpacing(6);
  auto *sessionLabel = new QLabel(
      trackerPanelText(QStringLiteral("title"), QStringLiteral("Tracker")),
      impl_->trackerPanel_);
  sessionRow->addWidget(sessionLabel);
  impl_->trackerPanelModeLabel_ = new QLabel(
      trackerPanelText(QStringLiteral("mode.point"), QStringLiteral("Point Tracker")),
      impl_->trackerPanel_);
  impl_->trackerPanelModeLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  sessionRow->addWidget(impl_->trackerPanelModeLabel_, 1);
  impl_->trackerCreatePanelButton_ = makePanelButton(
                  sessionRow, QStringLiteral("+"),
                  trackerPanelText(QStringLiteral("session.create_tooltip"), QStringLiteral("Create a tracker session for the active composition")),
                  [this]() {
                    if (!impl_) return;
                    auto *controller = impl_->activeRenderController();
                    if (!controller || controller->trackerJobRunning()) {
                      return;
                    }
                    if (auto *toolManager = ArtifactApplicationManager::instance()
                                                ? ArtifactApplicationManager::instance()->toolManager()
                                                : nullptr) {
                      toolManager->setActiveTool(ToolType::TrackPoint);
                    }
                    controller->trackerInitialize();
                    impl_->syncToolLabel(this);
                  });
  impl_->trackerDeletePanelButton_ = makePanelButton(sessionRow,
                  trackerPanelText(QStringLiteral("session.delete"), QStringLiteral("Delete")),
                  trackerPanelText(QStringLiteral("session.delete_tooltip"), QStringLiteral("Delete the active tracker")),
                  [this]() {
                    if (auto *c = impl_ ? impl_->activeRenderController() : nullptr;
                        c && !c->trackerJobRunning()) {
                      c->trackerDelete();
                    }
                  });
  trackerPanelLayout->addLayout(sessionRow);
  auto *trackerSessionRow = new QHBoxLayout();
  trackerSessionRow->setSpacing(4);
  impl_->trackerSessionPreviousPanelButton_ = makePanelButton(
      trackerSessionRow, QStringLiteral("‹"),
      trackerPanelText(QStringLiteral("session.previous_tooltip"),
                       QStringLiteral("Select the previous tracker session")),
      [this]() {
        if (auto *controller = impl_ ? impl_->activeRenderController() : nullptr) {
          controller->trackerCycleSession(-1);
        }
      });
  impl_->trackerSessionNamePanelLabel_ = new QLabel(
      trackerPanelText(QStringLiteral("session.none"),
                       QStringLiteral("No tracker session")),
      impl_->trackerPanel_);
  impl_->trackerSessionNamePanelLabel_->setWordWrap(true);
  trackerSessionRow->addWidget(impl_->trackerSessionNamePanelLabel_, 1);
  impl_->trackerSessionNextPanelButton_ = makePanelButton(
      trackerSessionRow, QStringLiteral("›"),
      trackerPanelText(QStringLiteral("session.next_tooltip"),
                       QStringLiteral("Select the next tracker session")),
      [this]() {
        if (auto *controller = impl_ ? impl_->activeRenderController() : nullptr) {
          controller->trackerCycleSession(1);
        }
      });
  trackerPanelLayout->addLayout(trackerSessionRow);
  auto *trackerSourceRow = new QHBoxLayout();
  trackerSourceRow->setSpacing(4);
  impl_->trackerSourcePreviousPanelButton_ = makePanelButton(
      trackerSourceRow, QStringLiteral("‹"),
      trackerPanelText(QStringLiteral("source.previous_tooltip"),
                       QStringLiteral("Select the previous trackable image source")),
      [this]() {
        if (auto *controller = impl_ ? impl_->activeRenderController() : nullptr) {
          controller->trackerCycleSourceLayer(-1);
        }
      });
  impl_->trackerPanelSourceLabel_ = new QLabel(
      trackerPanelText(QStringLiteral("source.select_image"),
                       QStringLiteral("Source: Select an image layer")),
      impl_->trackerPanel_);
  impl_->trackerPanelSourceLabel_->setWordWrap(true);
  trackerSourceRow->addWidget(impl_->trackerPanelSourceLabel_, 1);
  impl_->trackerSourceNextPanelButton_ = makePanelButton(
      trackerSourceRow, QStringLiteral("›"),
      trackerPanelText(QStringLiteral("source.next_tooltip"),
                       QStringLiteral("Select the next trackable image source")),
      [this]() {
        if (auto *controller = impl_ ? impl_->activeRenderController() : nullptr) {
          controller->trackerCycleSourceLayer(1);
        }
      });
  impl_->trackerSourceUseSelectionPanelButton_ = makePanelButton(
      trackerSourceRow,
      trackerPanelText(QStringLiteral("source.use_selection"),
                       QStringLiteral("Use Selection")),
      trackerPanelText(QStringLiteral("source.use_selection_tooltip"),
                       QStringLiteral("Use the currently selected layer as the tracking source")),
      [this]() {
        if (auto *controller = impl_ ? impl_->activeRenderController() : nullptr) {
          controller->trackerUseSelectedLayerAsSource();
        }
      });
  trackerPanelLayout->addLayout(trackerSourceRow);
  impl_->trackerPanelTargetLabel_ = new QLabel(
      trackerPanelText(QStringLiteral("source.select_target"),
                       QStringLiteral("Apply target: Select a layer")),
      impl_->trackerPanel_);
  impl_->trackerPanelTargetLabel_->setWordWrap(true);
  trackerPanelLayout->addWidget(impl_->trackerPanelTargetLabel_);

  auto *modeRow = new QHBoxLayout();
  modeRow->setSpacing(4);
  impl_->trackerPointModePanelButton_ = makePanelButton(
      modeRow, trackerPanelText(QStringLiteral("mode.point_button"), QStringLiteral("Point")),
      trackerPanelText(QStringLiteral("mode.point_tooltip"), QStringLiteral("Use point tracking")),
      [this]() {
        if (!impl_) return;
        if (auto *toolManager = ArtifactApplicationManager::instance()
                                    ? ArtifactApplicationManager::instance()->toolManager()
                                    : nullptr) {
          toolManager->setActiveTool(ToolType::TrackPoint);
        }
        if (auto *controller = impl_->activeRenderController()) controller->trackerUsePointMode();
        impl_->syncToolLabel(this);
      });
  impl_->trackerPlanarModePanelButton_ = makePanelButton(
      modeRow, trackerPanelText(QStringLiteral("mode.planar_button"), QStringLiteral("Planar")),
      trackerPanelText(QStringLiteral("mode.planar_tooltip"), QStringLiteral("Use four-corner planar tracking")),
                  [this]() {
                    if (!impl_) return;
                    if (auto *toolManager = ArtifactApplicationManager::instance()
                                                ? ArtifactApplicationManager::instance()->toolManager()
                                                : nullptr) {
                      toolManager->setActiveTool(ToolType::TrackPoint);
                    }
                    if (auto *controller = impl_->activeRenderController()) {
                      controller->trackerUsePlanarMode();
                    }
                    impl_->syncToolLabel(this);
                  });
  impl_->trackerPointModePanelButton_->setCheckable(true);
  impl_->trackerPlanarModePanelButton_->setCheckable(true);
  impl_->trackerPointModePanelButton_->setChecked(true);
  trackerPanelLayout->addLayout(modeRow);

  makeSectionLabel(trackerPanelText(QStringLiteral("section.setup"), QStringLiteral("Setup")));
  auto *setupRow = new QHBoxLayout();
  setupRow->setSpacing(6);
  impl_->trackerGeometryPanelButton_ = makePanelButton(setupRow,
                  trackerPanelText(QStringLiteral("setup.geometry"), QStringLiteral("Set Track Geometry")),
                  trackerPanelText(QStringLiteral("setup.geometry_tooltip"), QStringLiteral("Activate the tracking tool and edit its point or plane in the viewport")),
                  [this]() {
                    if (!impl_) return;
                    auto *controller = impl_->activeRenderController();
                    if (!controller || controller->trackerJobRunning()) return;
                    if (auto *toolManager = ArtifactApplicationManager::instance()
                                                ? ArtifactApplicationManager::instance()->toolManager()
                                                : nullptr) {
                      toolManager->setActiveTool(ToolType::TrackPoint);
                    }
                    impl_->syncToolLabel(this);
                  });
  impl_->trackerResetPanelButton_ = makePanelButton(setupRow,
                  trackerPanelText(QStringLiteral("setup.reset"), QStringLiteral("Reset Track")),
                  trackerPanelText(QStringLiteral("setup.reset_tooltip"), QStringLiteral("Clear track points, planar regions, and tracked results before a new solve")),
                  [this]() {
                    if (auto *c = impl_ ? impl_->activeRenderController() : nullptr;
                        c && !c->trackerJobRunning()) {
                      c->trackerReset();
                    }
                  });
  trackerPanelLayout->addLayout(setupRow);

  impl_->trackerPointControlsPanel_ = new QWidget(impl_->trackerPanel_);
  auto *pointControlsLayout =
      new QVBoxLayout(impl_->trackerPointControlsPanel_);
  pointControlsLayout->setContentsMargins(0, 0, 0, 0);
  pointControlsLayout->setSpacing(4);
  auto *pointControlsTitle = new QLabel(
      trackerPanelText(QStringLiteral("section.points"), QStringLiteral("Track Points")),
      impl_->trackerPointControlsPanel_);
  QFont pointControlsTitleFont = pointControlsTitle->font();
  pointControlsTitleFont.setBold(true);
  pointControlsTitle->setFont(pointControlsTitleFont);
  pointControlsLayout->addWidget(pointControlsTitle);
  auto *pointControlsRow = new QHBoxLayout();
  pointControlsRow->setSpacing(4);
  impl_->trackerPointCountPanelLabel_ = new QLabel(
      trackerPanelText(QStringLiteral("setup.point_count"), QStringLiteral("Tracking points: %1"))
          .arg(0), impl_->trackerPointControlsPanel_);
  impl_->trackerPointCountPanelLabel_->setAlignment(Qt::AlignCenter);
  pointControlsRow->addWidget(impl_->trackerPointCountPanelLabel_, 1);
  impl_->trackerAddPointPanelButton_ = makePanelButton(
      pointControlsRow,
      trackerPanelText(QStringLiteral("setup.add_point"), QStringLiteral("Add Point")),
      trackerPanelText(QStringLiteral("setup.add_point_tooltip"), QStringLiteral("Arm point placement, then click the viewport")),
      [this]() {
        if (!impl_) return;
        auto *controller = impl_->activeRenderController();
        if (!controller) return;
        controller->trackerTogglePointPlacement();
        if (controller->trackerPointPlacementArmed()) {
          if (auto *toolManager = ArtifactApplicationManager::instance()
                                      ? ArtifactApplicationManager::instance()->toolManager()
                                      : nullptr) {
            toolManager->setActiveTool(ToolType::TrackPoint);
          }
        }
        impl_->syncToolLabel(this);
      });
  impl_->trackerAddPointPanelButton_->setCheckable(true);
  impl_->trackerRemovePointPanelButton_ = makePanelButton(
      pointControlsRow,
      trackerPanelText(QStringLiteral("setup.remove_last_point"), QStringLiteral("Remove Last")),
      trackerPanelText(QStringLiteral("setup.remove_last_point_tooltip"), QStringLiteral("Remove the most recently placed point before analysis")),
      [this]() {
        if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) {
          c->trackerRemoveLastPoint();
        }
      });
  pointControlsLayout->addLayout(pointControlsRow);
  trackerPanelLayout->addWidget(impl_->trackerPointControlsPanel_);

  makeSectionLabel(trackerPanelText(QStringLiteral("section.settings"), QStringLiteral("Tracking Settings")));
  auto *settingsLayout = new QVBoxLayout();
  settingsLayout->setSpacing(4);
  impl_->trackerMethodPanelButton_ = makePanelButton(
      settingsLayout,
      trackerPanelText(QStringLiteral("settings.method_label"), QStringLiteral("Method: Optical Flow")),
      trackerPanelText(QStringLiteral("settings.method_tooltip"), QStringLiteral("Cycle the tracking algorithm used for analysis")),
      [this]() {
        if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) {
          c->trackerCycleMethod();
        }
      });
  auto *confidenceRow = new QHBoxLayout();
  confidenceRow->setSpacing(4);
  impl_->trackerConfidenceDownPanelButton_ = makePanelButton(
      confidenceRow, QStringLiteral("−"),
      trackerPanelText(QStringLiteral("settings.confidence_down_tooltip"), QStringLiteral("Lower confidence threshold by 5%")),
      [this]() {
        if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) {
          c->trackerAdjustConfidenceThreshold(-0.05);
        }
      });
  impl_->trackerConfidenceThresholdPanelLabel_ = new QLabel(
      trackerPanelText(QStringLiteral("settings.confidence_threshold"), QStringLiteral("Confidence threshold: %1%"))
          .arg(50), impl_->trackerPanel_);
  impl_->trackerConfidenceThresholdPanelLabel_->setAlignment(Qt::AlignCenter);
  confidenceRow->addWidget(impl_->trackerConfidenceThresholdPanelLabel_, 1);
  impl_->trackerConfidenceUpPanelButton_ = makePanelButton(
      confidenceRow, QStringLiteral("+"),
      trackerPanelText(QStringLiteral("settings.confidence_up_tooltip"), QStringLiteral("Raise confidence threshold by 5%")),
      [this]() {
        if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) {
          c->trackerAdjustConfidenceThreshold(0.05);
        }
      });
  settingsLayout->addLayout(confidenceRow);
  trackerPanelLayout->addLayout(settingsLayout);

  makeSectionLabel(trackerPanelText(QStringLiteral("section.analyze"), QStringLiteral("Analyze")));
  auto *analyzeRow = new QHBoxLayout();
  analyzeRow->setSpacing(4);
  impl_->trackerTrackBackwardPanelButton_ = makePanelButton(
      analyzeRow, QStringLiteral("|◀"), trackerPanelText(QStringLiteral("analyze.backward"), QStringLiteral("Track backward")),
      [this]() { if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) c->trackerTrackBackward(); });
  impl_->trackerStopPanelButton_ = makePanelButton(
      analyzeRow, QStringLiteral("■"), trackerPanelText(QStringLiteral("analyze.stop"), QStringLiteral("Stop tracking")),
      [this]() { if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) c->trackerStop(); });
  impl_->trackerTrackForwardPanelButton_ = makePanelButton(
      analyzeRow, QStringLiteral("▶"), trackerPanelText(QStringLiteral("analyze.forward"), QStringLiteral("Track forward")),
      [this]() { if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) c->trackerTrackForward(); });
  impl_->trackerTrackAllPanelButton_ = makePanelButton(
      analyzeRow, QStringLiteral("▶|"), trackerPanelText(QStringLiteral("analyze.full_sequence"), QStringLiteral("Track full sequence")),
      [this]() { if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) c->trackerTrackAll(); });
  trackerPanelLayout->addLayout(analyzeRow);
  auto *stepRow = new QHBoxLayout();
  stepRow->setSpacing(4);
  impl_->trackerStepBackwardPanelButton_ = makePanelButton(
      stepRow, QStringLiteral("−1"),
      trackerPanelText(QStringLiteral("analyze.step_backward"), QStringLiteral("Track one frame backward")),
      [this]() { if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) c->trackerTrackStepBackward(); });
  impl_->trackerStepForwardPanelButton_ = makePanelButton(
      stepRow, QStringLiteral("+1"),
      trackerPanelText(QStringLiteral("analyze.step_forward"), QStringLiteral("Track one frame forward")),
      [this]() { if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) c->trackerTrackStepForward(); });
  trackerPanelLayout->addLayout(stepRow);
  impl_->trackerPanelProgress_ = new QProgressBar(impl_->trackerPanel_);
  impl_->trackerPanelProgress_->setRange(0, 100);
  impl_->trackerPanelProgress_->setValue(0);
  impl_->trackerPanelProgress_->setTextVisible(false);
  impl_->trackerPanelProgress_->setFormat(QStringLiteral("%p%"));
  impl_->trackerPanelProgress_->setFixedHeight(14);
  trackerPanelLayout->addWidget(impl_->trackerPanelProgress_);

  makeSectionLabel(trackerPanelText(QStringLiteral("section.quality"), QStringLiteral("Quality")));
  auto *reviewProblemRow = new QHBoxLayout();
  impl_->trackerReviewPreviousProblemPanelButton_ = makePanelButton(
      reviewProblemRow,
      trackerPanelText(QStringLiteral("quality.review_previous"), QStringLiteral("Previous Issue")),
      trackerPanelText(QStringLiteral("quality.review_previous_tooltip"), QStringLiteral("Jump to the previous problem frame")),
      [this]() { if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) c->trackerPreviousProblemFrame(); });
  impl_->trackerReviewProblemsPanelButton_ = makePanelButton(
      reviewProblemRow,
      trackerPanelText(QStringLiteral("quality.review_next"), QStringLiteral("Next Issue")),
      trackerPanelText(QStringLiteral("quality.review_tooltip"), QStringLiteral("Jump to the next problem frame")),
      [this]() { if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) c->trackerNextProblemFrame(); });
  trackerPanelLayout->addLayout(reviewProblemRow);
  impl_->trackerSmoothPanelButton_ = makePanelButton(
      trackerPanelLayout,
      trackerPanelText(QStringLiteral("quality.smooth"), QStringLiteral("Smooth Track")),
      trackerPanelText(QStringLiteral("quality.smooth_tooltip"), QStringLiteral("Apply a five-frame moving average to active tracking points")),
      [this]() { if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) c->trackerSmooth(); });
  impl_->trackerRemoveOutliersPanelButton_ = makePanelButton(
      trackerPanelLayout,
      trackerPanelText(QStringLiteral("quality.remove_outliers"), QStringLiteral("Remove Outliers")),
      trackerPanelText(QStringLiteral("quality.remove_outliers_tooltip"), QStringLiteral("Deactivate velocity outliers and flag their frames for review")),
      [this]() { if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) c->trackerRemoveOutliers(); });
  impl_->trackerFilterConfidencePanelButton_ = makePanelButton(
      trackerPanelLayout,
      trackerPanelText(QStringLiteral("quality.filter_confidence"), QStringLiteral("Filter Confidence")),
      trackerPanelText(QStringLiteral("quality.filter_confidence_tooltip"), QStringLiteral("Deactivate points below the configured tracking-confidence threshold")),
      [this]() { if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) c->trackerFilterByConfidence(); });

  auto *qualitySummaryRow = new QHBoxLayout();
  auto *qualityMetricsColumn = new QVBoxLayout();
  qualityMetricsColumn->setContentsMargins(0, 0, 0, 0);
  qualityMetricsColumn->setSpacing(2);
  impl_->trackerPanelQualityLabel_ = new QLabel(
                                                trackerPanelText(QStringLiteral("quality.confidence_empty"), QStringLiteral("Confidence —")),
                                                impl_->trackerPanel_);
  impl_->trackerPanelProblemsLabel_ = new QLabel(
                                                 trackerPanelText(QStringLiteral("quality.problem_frames"), QStringLiteral("Problem frames %1")).arg(0),
                                                 impl_->trackerPanel_);
  impl_->trackerPanelFrameReviewLabel_ = new QLabel(
      trackerPanelText(QStringLiteral("quality.frame_unavailable"), QStringLiteral("Frame %1 • No result")).arg(0),
      impl_->trackerPanel_);
  impl_->trackerPanelFramesLabel_ = new QLabel(
                                               trackerPanelText(QStringLiteral("quality.tracked_frames"), QStringLiteral("Tracked frames %1")).arg(0),
                                               impl_->trackerPanel_);
  qualityMetricsColumn->addWidget(impl_->trackerPanelQualityLabel_);
  qualityMetricsColumn->addWidget(impl_->trackerPanelProblemsLabel_);
  qualityMetricsColumn->addWidget(impl_->trackerPanelFrameReviewLabel_);
  qualityMetricsColumn->addWidget(impl_->trackerPanelFramesLabel_);
  qualitySummaryRow->addLayout(qualityMetricsColumn, 3);
  impl_->trackerPanelConfidenceChart_ = new TrackerConfidenceChart(impl_->trackerPanel_);
  impl_->trackerPanelConfidenceChart_->setToolTip(
      trackerPanelText(QStringLiteral("quality.chart_tooltip"),
                       QStringLiteral("Confidence by result time; dashed line shows threshold, broken segments show missing intervals")));
  impl_->trackerPanelConfidenceChart_->setAccessibleDescription(
      impl_->trackerPanelConfidenceChart_->toolTip());
  qualitySummaryRow->addWidget(impl_->trackerPanelConfidenceChart_, 2);
  trackerPanelLayout->addLayout(qualitySummaryRow);

  makeSectionLabel(trackerPanelText(QStringLiteral("section.apply"), QStringLiteral("Apply")));
  auto *applyPointRow = new QHBoxLayout();
  applyPointRow->setSpacing(6);
  impl_->trackerApplyPositionPanelButton_ = makePanelButton(
      applyPointRow,
      trackerPanelText(QStringLiteral("apply.position"), QStringLiteral("Bake Position")),
      trackerPanelText(QStringLiteral("apply.position_tooltip"), QStringLiteral("Apply the point track to the selected layer or create a Null layer")),
      [this]() {
        if (auto *c = impl_ ? impl_->activeRenderController() : nullptr;
            c && impl_->confirmTrackerBakeIfProblems(this, c->trackerProblemFrameCount())) {
          c->trackerApplyToPosition();
        }
      });
  impl_->trackerApplyAnchorPanelButton_ = makePanelButton(
      applyPointRow,
      trackerPanelText(QStringLiteral("apply.anchor"), QStringLiteral("Bake Anchor")),
      trackerPanelText(QStringLiteral("apply.anchor_tooltip"), QStringLiteral("Apply the point track to the selected layer's anchor")),
      [this]() {
        if (auto *c = impl_ ? impl_->activeRenderController() : nullptr;
            c && impl_->confirmTrackerBakeIfProblems(this, c->trackerProblemFrameCount())) {
          c->trackerApplyToAnchor();
        }
      });
  trackerPanelLayout->addLayout(applyPointRow);
  impl_->trackerApplyAllPanelButton_ = makePanelButton(
      trackerPanelLayout,
      trackerPanelText(QStringLiteral("apply.all_points"), QStringLiteral("Create Nulls for All Points")),
      trackerPanelText(QStringLiteral("apply.all_points_tooltip"), QStringLiteral("Create one Null layer per tracked point")),
      [this]() {
        if (auto *c = impl_ ? impl_->activeRenderController() : nullptr;
            c && impl_->confirmTrackerBakeIfProblems(this, c->trackerProblemFrameCount())) {
          c->trackerApplyAllPoints();
        }
      });
  impl_->trackerApplyCornerPinPanelButton_ = makePanelButton(
      trackerPanelLayout,
      trackerPanelText(QStringLiteral("apply.corner_pin"), QStringLiteral("Apply Corner Pin")),
      trackerPanelText(QStringLiteral("apply.corner_pin_tooltip"), QStringLiteral("Apply planar tracking to Corner Pin on the selected layer")),
      [this]() {
        if (auto *c = impl_ ? impl_->activeRenderController() : nullptr;
            c && impl_->confirmTrackerBakeIfProblems(this, c->trackerProblemFrameCount())) {
          c->trackerApplyPlanarCornerPin();
        }
      });
  impl_->trackerApplyMaskPanelButton_ = makePanelButton(
      trackerPanelLayout,
      trackerPanelText(QStringLiteral("apply.mask"), QStringLiteral("Apply Track to Mask")),
      trackerPanelText(QStringLiteral("apply.mask_tooltip"), QStringLiteral("Apply planar tracking to the selected mask path")),
      [this]() {
        if (auto *c = impl_ ? impl_->activeRenderController() : nullptr;
            c && impl_->confirmTrackerBakeIfProblems(this, c->trackerProblemFrameCount())) {
          c->trackerApplyToMask();
        }
      });
  auto *maskPathRow = new QHBoxLayout();
  impl_->trackerMaskPathPreviousPanelButton_ = makePanelButton(
      maskPathRow, QStringLiteral("‹"),
      trackerPanelText(QStringLiteral("apply.mask_previous_tooltip"), QStringLiteral("Select previous mask path")),
      [this]() { if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) { c->trackerCycleMaskPath(-1); impl_->refreshTrackerPanel(); } });
  impl_->trackerMaskPathPanelLabel_ = new QLabel(impl_->trackerPanel_);
  impl_->trackerMaskPathPanelLabel_->setAlignment(Qt::AlignCenter);
  maskPathRow->addWidget(impl_->trackerMaskPathPanelLabel_, 1);
  impl_->trackerMaskPathNextPanelButton_ = makePanelButton(
      maskPathRow, QStringLiteral("›"),
      trackerPanelText(QStringLiteral("apply.mask_next_tooltip"), QStringLiteral("Select next mask path")),
      [this]() { if (auto *c = impl_ ? impl_->activeRenderController() : nullptr) { c->trackerCycleMaskPath(1); impl_->refreshTrackerPanel(); } });
  trackerPanelLayout->insertLayout(trackerPanelLayout->count() - 1, maskPathRow);
  trackerPanelLayout->addStretch(1);
  auto *statusLine = new QFrame(impl_->trackerPanel_);
  statusLine->setFrameShape(QFrame::HLine);
  trackerPanelLayout->addWidget(statusLine);
  impl_->trackerPanelStatusLabel_ = new QLabel(
      trackerPanelText(QStringLiteral("status.ready"), QStringLiteral("Ready")),
      impl_->trackerPanel_);
  trackerPanelLayout->addWidget(impl_->trackerPanelStatusLabel_);

  auto *gizmoMenu = new QMenu(this);
  polishEditorMenu(gizmoMenu, this);
  gizmoMenu->setIcon(
      loadEditorMenuIcon(QStringLiteral("MaterialVS/neutral/transform.svg")));
  auto *gizmoGroup = new QActionGroup(this);
  gizmoGroup->setExclusive(true);
  const auto addGizmoAction = [&](const QString &text, const QString &iconPath,
                                  TransformGizmo::Mode mode, bool checked) {
    QAction *action = gizmoMenu->addAction(text);
    action->setCheckable(true);
    action->setChecked(checked);
    action->setIcon(loadEditorMenuIcon(iconPath));
    gizmoGroup->addAction(action);
    connect(action, &QAction::triggered, this, [this, mode]() {
      if (impl_->renderController_) {
        impl_->renderController_->setGizmoMode(mode);
      }
      impl_->refreshViewportStateLabels();
    });
  };
  addGizmoAction(QStringLiteral("Gizmo: Selection (Move + Frame)"),
                 QStringLiteral("MaterialVS/neutral/view_sidebar.svg"),
                 TransformGizmo::Mode::All, true);
  addGizmoAction(QStringLiteral("Gizmo: Move"),
                 QStringLiteral("MaterialVS/neutral/transform.svg"),
                 TransformGizmo::Mode::Move, false);
  addGizmoAction(QStringLiteral("Gizmo: Rotate"),
                 QStringLiteral("Material/redo.svg"),
                 TransformGizmo::Mode::Rotate, false);
  addGizmoAction(QStringLiteral("Gizmo: Scale"),
                 QStringLiteral("MaterialVS/neutral/crop.svg"),
                 TransformGizmo::Mode::Scale, false);
  addGizmoAction(QStringLiteral("Gizmo: Full"),
                 QStringLiteral("MaterialVS/neutral/transform.svg"),
                 TransformGizmo::Mode::Full, false);
  addGizmoAction(QStringLiteral("Gizmo: Anchor Point"),
                 QStringLiteral("MaterialVS/neutral/view_sidebar.svg"),
                 TransformGizmo::Mode::AnchorPoint, false);
  gizmoMenu->addSeparator();
  impl_->gizmoVisibleAction_ = gizmoMenu->addAction(QStringLiteral("Show Gizmo"));
  impl_->gizmoVisibleAction_->setCheckable(true);
  impl_->gizmoVisibleAction_->setChecked(true);
  QObject::connect(impl_->gizmoVisibleAction_, &QAction::toggled, this,
                   [this](bool checked) {
                     if (!impl_) {
                       return;
                     }
                     if (auto *controller = impl_->renderController_) {
                       controller->setShowGizmoOverlay(checked);
                     }
                     impl_->forEachActiveSecondaryController(
                         [checked](CompositionRenderController *controller) {
                           controller->setShowGizmoOverlay(checked);
                         });
                     impl_->refreshViewportStateLabels();
                   });
  impl_->gizmoModeButton_ = new QToolButton(impl_->topToolbar_);
  impl_->gizmoModeButton_->setText(impl_->gizmoButtonLabel());
  impl_->gizmoModeButton_->setMenu(gizmoMenu);
  impl_->gizmoModeButton_->setIcon(
      loadEditorMenuIcon(QStringLiteral("MaterialVS/neutral/transform.svg")));
  impl_->gizmoModeButton_->setToolTip(impl_->gizmoButtonTooltip());
  impl_->gizmoModeButton_->setAccessibleName(QStringLiteral("Transform gizmo"));
  impl_->gizmoModeButton_->setAccessibleDescription(QStringLiteral("Choose transform gizmo mode and visibility"));
  impl_->gizmoModeButton_->setPopupMode(QToolButton::InstantPopup);
  impl_->topToolbar_->addWidget(impl_->gizmoModeButton_);

  impl_->chromeStrip_ = new QFrame(this);
  impl_->chromeStrip_->setObjectName(QStringLiteral("compositionChromeStrip"));
  impl_->chromeStrip_->setFrameShape(QFrame::NoFrame);
  impl_->chromeStrip_->setFrameShadow(QFrame::Plain);
  impl_->chromeStrip_->setAutoFillBackground(true);
  impl_->chromeStrip_->setFixedHeight(34);
  impl_->chromeStrip_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  {
    QPalette pal = impl_->chromeStrip_->palette();
    pal.setColor(QPalette::Window, QColor(theme.secondaryBackgroundColor));
    pal.setColor(QPalette::WindowText, QColor(theme.textColor));
    impl_->chromeStrip_->setPalette(pal);
  }
  auto *chromeLayout = new QHBoxLayout(impl_->chromeStrip_);
  chromeLayout->setContentsMargins(6, 0, 6, 0);
  chromeLayout->setSpacing(2);
  impl_->chromeTitleLabel_ =
      new CompositionChromeTabLabel(impl_->chromeStrip_);
  impl_->chromeTitleLabel_->setText(QStringLiteral("Composition"));
  impl_->chromeDetailLabel_ = new QLabel(
      QStringLiteral("Layer Solo"),
      impl_->chromeStrip_);
  impl_->chromeMetaLabel_ =
      new QLabel(QStringLiteral("Render paused  |  No focus"),
                 impl_->chromeStrip_);
  impl_->chromeMetaLabel_->hide();
  QFont titleFont = impl_->chromeTitleLabel_->font();
  titleFont.setBold(true);
  titleFont.setPointSize(std::max(8, titleFont.pointSize()));
  impl_->chromeTitleLabel_->setFont(titleFont);
  QLabel *chromeTabs[] = {impl_->chromeTitleLabel_, impl_->chromeDetailLabel_};
  for (QLabel *tab : chromeTabs) {
    tab->setFrameShape(QFrame::NoFrame);
    tab->setFrameShadow(QFrame::Plain);
    tab->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    tab->setContentsMargins(12, 0,
                            tab == impl_->chromeTitleLabel_ ? 24 : 12, 0);
    tab->setMinimumWidth(132);
    tab->setMaximumHeight(30);
    tab->setAttribute(Qt::WA_StyledBackground, true);
    tab->setAutoFillBackground(true);
    tab->setProperty("artifactCompositionChromeTab", true);
    tab->setProperty("artifactCompositionChromeTabActive",
                     tab == impl_->chromeTitleLabel_);
    QPalette tabPalette = tab->palette();
    tabPalette.setColor(QPalette::Window,
                        tab == impl_->chromeTitleLabel_
                            ? QColor(theme.buttonPressedColor)
                            : QColor(theme.secondaryBackgroundColor));
    tabPalette.setColor(QPalette::WindowText, QColor(theme.textColor));
    tab->setPalette(tabPalette);
  }
  impl_->chromeTitleLabel_->setContextMenuHandler(
      [this](const QPoint &globalPosition) {
        if (impl_) {
          impl_->showDocumentTabMenu(this, globalPosition);
        }
      });
  impl_->breadcrumbButton_ = new QToolButton(impl_->chromeStrip_);
  impl_->breadcrumbButton_->setAutoRaise(true);
  impl_->breadcrumbButton_->setToolButtonStyle(Qt::ToolButtonTextOnly);
  impl_->breadcrumbButton_->setText(QStringLiteral("Navigate"));
  impl_->breadcrumbButton_->setToolTip(
      QStringLiteral("Navigate parent/child compositions"));
  impl_->breadcrumbMenu_ = new QMenu(impl_->breadcrumbButton_);
  polishEditorMenu(impl_->breadcrumbMenu_, this);
  impl_->breadcrumbButton_->setMenu(impl_->breadcrumbMenu_);
  impl_->breadcrumbButton_->setPopupMode(QToolButton::InstantPopup);
  chromeLayout->addWidget(impl_->chromeTitleLabel_, 0);
  chromeLayout->addWidget(impl_->breadcrumbButton_, 1);
  chromeLayout->addWidget(impl_->chromeDetailLabel_, 0);
  chromeLayout->addStretch(1);
  chromeLayout->addWidget(impl_->chromeMetaLabel_, 0,
                          Qt::AlignRight | Qt::AlignVCenter);

  auto *pivotMenu = new QMenu(this);
  polishEditorMenu(pivotMenu, this);
  auto *pivotGroup = new QActionGroup(this);
  pivotGroup->setExclusive(true);
  const auto addPivotAction = [&](const QString &text, int preset,
                                  bool checked) {
    QAction *action = pivotMenu->addAction(text);
    action->setCheckable(true);
    action->setChecked(checked);
    pivotGroup->addAction(action);
    connect(action, &QAction::triggered, this, [this, preset]() {
      if (impl_ && impl_->renderController_) {
        impl_->renderController_->setSelected2DAnchorPreset(preset);
      }
    });
  };
  addPivotAction(QStringLiteral("Pivot: Top Left"), 0, false);
  addPivotAction(QStringLiteral("Pivot: Top Center"), 1, false);
  addPivotAction(QStringLiteral("Pivot: Top Right"), 2, false);
  addPivotAction(QStringLiteral("Pivot: Center Left"), 3, false);
  addPivotAction(QStringLiteral("Pivot: Center"), 4, false);
  addPivotAction(QStringLiteral("Pivot: Center Right"), 5, false);
  addPivotAction(QStringLiteral("Pivot: Bottom Left"), 6, false);
  addPivotAction(QStringLiteral("Pivot: Bottom Center"), 7, false);
  addPivotAction(QStringLiteral("Pivot: Bottom Right"), 8, false);
  impl_->pivotModeButton_ = new QToolButton(impl_->topToolbar_);
  impl_->pivotModeButton_->setText(QStringLiteral("Pivot"));
  impl_->pivotModeButton_->setMenu(pivotMenu);
  impl_->pivotModeButton_->setPopupMode(QToolButton::InstantPopup);
  impl_->pivotModeButton_->setAccessibleName(QStringLiteral("Pivot mode"));
  impl_->pivotModeButton_->setAccessibleDescription(QStringLiteral("Choose the transform pivot position"));
  impl_->topToolbar_->addWidget(impl_->pivotModeButton_);

  impl_->immersiveAction_ =
      impl_->topToolbar_->addAction(QStringLiteral("Immersive"));
  impl_->immersiveAction_->setCheckable(true);
  impl_->immersiveAction_->setShortcut(QKeySequence(Qt::Key_F11));
  impl_->immersiveAction_->setToolTip(
      QStringLiteral("Toggle immersive fullscreen mode"));
  QObject::connect(impl_->immersiveAction_, &QAction::toggled, this,
                   [this](bool checked) {
                     if (impl_) {
                       impl_->toggleImmersiveMode(this, checked);
                     }
                   });
  QObject::connect(impl_->quickScreenshotAction_, &QAction::triggered, this,
                   [this]() {
                     if (impl_) {
                       impl_->saveQuickScreenshot(this);
                     }
                   });
  QObject::connect(impl_->advancedScreenshotAction_, &QAction::triggered, this,
                   [this]() {
                     if (impl_) {
                       impl_->saveAdvancedScreenshot(this);
                     }
                   });
  QObject::connect(impl_->viewportRenderOutputAction_, &QAction::triggered, this,
                   [this]() {
                     if (impl_) {
                       impl_->saveViewportRenderOutput(this);
                     }
                   });

  const auto configureHud = [&theme](QToolBar *hud) {
    hud->setMovable(false);
    hud->setFloatable(false);
    hud->setIconSize(QSize(20, 20));
    hud->setToolButtonStyle(Qt::ToolButtonIconOnly);
    hud->setAutoFillBackground(true);
    QPalette pal = hud->palette();
    pal.setColor(QPalette::Window, QColor(theme.secondaryBackgroundColor));
    pal.setColor(QPalette::Button, QColor(theme.secondaryBackgroundColor));
    pal.setColor(QPalette::WindowText, QColor(theme.textColor));
    pal.setColor(QPalette::ButtonText, QColor(theme.textColor));
    hud->setPalette(pal);
    hud->hide();
  };
  impl_->toolHud_ = new QToolBar(this);
  impl_->toolHud_->setObjectName(QStringLiteral("compositionToolHud"));
  configureHud(impl_->toolHud_);
  impl_->toolHud_->setProperty(
      "artifactHudOffset",
      ArtifactCore::LayeredConfigStore::instance().value(
          QStringLiteral("Viewport/Hud/ToolOffset")));
  impl_->toolHud_->addWidget(new ViewportHudGrip(
      impl_->toolHud_, QStringLiteral("Viewport/Hud/ToolOffset")));
  // Keep editing tools in the permanent toolbar.  The viewport remains a
  // clean render/manipulation surface instead of carrying floating chrome.
  impl_->gizmoModeButton_->setToolButtonStyle(Qt::ToolButtonIconOnly);
  impl_->gizmoModeButton_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/toolbar_tool_move.svg")));
  impl_->pivotModeButton_->setToolButtonStyle(Qt::ToolButtonIconOnly);
  impl_->pivotModeButton_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/toolbar_tool_anchor.svg")));
  impl_->editTextAction_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/toolbar_tool_text.svg")));
  impl_->motionPathAction_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/toolbar_tool_pen.svg")));

  impl_->zoomHud_ = new QToolBar(this);
  impl_->zoomHud_->setObjectName(QStringLiteral("compositionZoomHud"));
  configureHud(impl_->zoomHud_);
  impl_->zoomHud_->setProperty(
      "artifactHudOffset",
      ArtifactCore::LayeredConfigStore::instance().value(
          QStringLiteral("Viewport/Hud/ZoomOffset")));
  impl_->zoomHud_->addWidget(new ViewportHudGrip(
      impl_->zoomHud_, QStringLiteral("Viewport/Hud/ZoomOffset")));
  impl_->resetAction_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/toolbar_home_surface.svg")));
  impl_->zoomInAction_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/toolbar_zoom_in.svg")));
  impl_->zoomOutAction_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/toolbar_zoom_out.svg")));
  impl_->zoomFitAction_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/toolbar_zoom_fit.svg")));
  impl_->zoom100Action_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/toolbar_zoom_100.svg")));
  impl_->immersiveAction_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/fit_screen.svg")));
  const auto topActions = impl_->topToolbar_->actions();
  for (QAction *action : topActions) {
    QWidget *widget = impl_->topToolbar_->widgetForAction(action);
    const bool keep = action == impl_->previewOrbitAction_ ||
                       action == impl_->editTextAction_ ||
                       action == impl_->motionPathAction_ ||
                       widget == impl_->workspaceModeButton_ ||
                       widget == impl_->toolModeButton_ ||
                       widget == impl_->gizmoModeButton_ ||
                       widget == impl_->pivotModeButton_ ||
                       widget == impl_->screenshotButton_ ||
                       widget == impl_->viewportRenderOutputButton_;
    if (!keep) {
      impl_->topToolbar_->removeAction(action);
    } else if (widget) {
      widget->setProperty("artifactViewportToolbarButton", true);
    }
  }

  impl_->viewportRenderOutputButton_->setText(QStringLiteral("Render"));

  // Bottom Bar (Viewer Controls)
  impl_->bottomBar_ = new QWidget(this);
  impl_->bottomBar_->setObjectName(QStringLiteral("compositionBottomBar"));
  impl_->bottomBar_->setMinimumHeight(Accessibility::scaledSize(28));
  impl_->bottomBar_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  impl_->bottomBar_->setAutoFillBackground(true);
  {
    QPalette pal = impl_->bottomBar_->palette();
    pal.setColor(QPalette::Window, QColor(theme.secondaryBackgroundColor));
    pal.setColor(QPalette::WindowText, QColor(theme.textColor));
    impl_->bottomBar_->setPalette(pal);
  }

  auto *bottomLayout = new QHBoxLayout(impl_->bottomBar_);
  bottomLayout->setContentsMargins(6, 2, 6, 2);
  bottomLayout->setSpacing(4);

  const auto makeActionButton = [this](QAction *action) {
    auto *button = new QToolButton(impl_->bottomBar_);
    button->setDefaultAction(action);
    button->setAutoRaise(true);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setMinimumHeight(Accessibility::scaledSize(24));
    return button;
  };
  impl_->zoom100Action_->setText(QStringLiteral("100%"));
  impl_->zoomFitAction_->setText(QStringLiteral("Fit"));
  impl_->zoomControlButton_ = makeActionButton(impl_->zoom100Action_);
  impl_->fitControlButton_ = makeActionButton(impl_->zoomFitAction_);

  // Compact VP arrangement HUD. Keeping these actions in the persistent
  // bottom strip makes multi-layer layout a one-click operation without
  // reopening the viewport context menu.
  impl_->arrangeHudButton_ = new QToolButton(impl_->bottomBar_);
  impl_->arrangeHudButton_->setText(QStringLiteral("Arrange"));
  impl_->arrangeHudButton_->setToolTip(
      QStringLiteral("Fit, align, and distribute selected layers"));
  impl_->arrangeHudButton_->setPopupMode(QToolButton::InstantPopup);
  impl_->arrangeHudButton_->setAutoRaise(true);
  impl_->arrangeHudButton_->setToolButtonStyle(Qt::ToolButtonTextOnly);
  auto *arrangeMenu = new QMenu(this);
  polishEditorMenu(arrangeMenu, this);
  const auto addArrangeAction = [this, arrangeMenu](
                                    const QString &label,
                                    std::function<void(CompositionRenderController *)> fn) {
    QAction *action = arrangeMenu->addAction(label);
    QObject::connect(action, &QAction::triggered, this, [this, fn = std::move(fn)]() {
      if (impl_) {
        if (auto *controller = impl_->activeRenderController()) {
          fn(controller);
        }
      }
    });
  };
  addArrangeAction(QStringLiteral("Fit to Comp"), [](auto *c) {
    c->fitSelectedToComp(Artifact::ArrangeFitMode::Fit);
  });
  addArrangeAction(QStringLiteral("Fill Comp"), [](auto *c) {
    c->fitSelectedToComp(Artifact::ArrangeFitMode::Fill);
  });
  addArrangeAction(QStringLiteral("Stretch to Comp"), [](auto *c) {
    c->fitSelectedToComp(Artifact::ArrangeFitMode::Stretch);
  });
  arrangeMenu->addSeparator();
  addArrangeAction(QStringLiteral("Align Left"), [](auto *c) {
    c->alignSelectedLayers(Artifact::ArrangeAlignMode::Left);
  });
  addArrangeAction(QStringLiteral("Align Center"), [](auto *c) {
    c->alignSelectedLayers(Artifact::ArrangeAlignMode::CenterH);
  });
  addArrangeAction(QStringLiteral("Align Right"), [](auto *c) {
    c->alignSelectedLayers(Artifact::ArrangeAlignMode::Right);
  });
  addArrangeAction(QStringLiteral("Align Top"), [](auto *c) {
    c->alignSelectedLayers(Artifact::ArrangeAlignMode::Top);
  });
  addArrangeAction(QStringLiteral("Align Middle"), [](auto *c) {
    c->alignSelectedLayers(Artifact::ArrangeAlignMode::CenterV);
  });
  addArrangeAction(QStringLiteral("Align Bottom"), [](auto *c) {
    c->alignSelectedLayers(Artifact::ArrangeAlignMode::Bottom);
  });
  arrangeMenu->addSeparator();
  addArrangeAction(QStringLiteral("Distribute Horizontal"), [](auto *c) {
    c->distributeSelectedLayers(Artifact::ArrangeDistributeAxis::Horizontal);
  });
  addArrangeAction(QStringLiteral("Distribute Vertical"), [](auto *c) {
    c->distributeSelectedLayers(Artifact::ArrangeDistributeAxis::Vertical);
  });
  impl_->arrangeHudButton_->setMenu(arrangeMenu);

  // Resolution Dropdown — wired to PreviewQualityPreset
  impl_->resolutionCombo_ = new QComboBox(impl_->bottomBar_);
  impl_->resolutionCombo_->addItem("Full", QVariant::fromValue(static_cast<int>(
                                               PreviewQualityPreset::Final)));
  impl_->resolutionCombo_->addItem("Half", QVariant::fromValue(static_cast<int>(
                                               PreviewQualityPreset::Preview)));
  impl_->resolutionCombo_->addItem(
      "Quarter",
      QVariant::fromValue(static_cast<int>(PreviewQualityPreset::Draft)));
  impl_->resolutionCombo_->setMinimumWidth(70);
  impl_->resolutionCombo_->setAccessibleName(QStringLiteral("Preview quality"));
  impl_->resolutionCombo_->setAccessibleDescription(QStringLiteral("Choose the composition preview resolution"));
  {
    QPalette pal = impl_->resolutionCombo_->palette();
    pal.setColor(QPalette::Base, QColor(theme.backgroundColor));
    pal.setColor(QPalette::Button, QColor(theme.secondaryBackgroundColor));
    pal.setColor(QPalette::Text, QColor(theme.textColor));
    impl_->resolutionCombo_->setPalette(pal);
  }

  // Refining status: shows bounded-refinement progress next to the
  // quality combo after a viewport interaction ends, then a timed
  // full-quality flash. Polled on a UI timer (100 ms) because the
  // controller render tick has no frame-present callback into the
  // editor chrome; the label only changes text when the state does.
  impl_->refiningStatusLabel_ = new QLabel(impl_->bottomBar_);
  impl_->refiningStatusLabel_->setAccessibleName(QStringLiteral("Refining status"));
  impl_->refiningStatusLabel_->setAccessibleDescription(
      QStringLiteral("Shows full-quality refinement progress after viewport interaction"));
  impl_->refiningStatusLabel_->setVisible(false);
  impl_->refiningStatusTimer_ = new QTimer(this);
  impl_->refiningStatusTimer_->setInterval(100);
  QObject::connect(impl_->refiningStatusTimer_, &QTimer::timeout, this,
                   [this]() { impl_->syncRefiningStatusLabel(); });
  impl_->refiningStatusTimer_->start();

  // Fast Preview Button (Lightning)
  impl_->fastPreviewBtn_ = new QToolButton(impl_->bottomBar_);
  impl_->fastPreviewBtn_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/quality_preview.svg")));
  impl_->fastPreviewBtn_->setToolTip("Fast Preview (Lightning)");
  impl_->fastPreviewBtn_->setAccessibleName(QStringLiteral("Fast Preview"));
  impl_->fastPreviewBtn_->setAccessibleDescription(QStringLiteral("Choose a fast preview quality preset"));
  impl_->fastPreviewBtn_->setPopupMode(QToolButton::InstantPopup);
  {
    QPalette pal = impl_->fastPreviewBtn_->palette();
    pal.setColor(QPalette::ButtonText, QColor(theme.textColor));
    impl_->fastPreviewBtn_->setPalette(pal);
  }

  auto *fastPreviewMenu = new QMenu(this);
  polishEditorMenu(fastPreviewMenu, this);
  QAction *fpOff = fastPreviewMenu->addAction("Off");
  QAction *fpAdaptive = fastPreviewMenu->addAction("Adaptive Resolution");
  QAction *fpDraft = fastPreviewMenu->addAction("Fast Draft");
  fpOff->setCheckable(true);
  fpAdaptive->setCheckable(true);
  fpDraft->setCheckable(true);
  fpOff->setChecked(true);
  auto *fpGroup = new QActionGroup(fastPreviewMenu);
  fpGroup->setExclusive(true);
  fpGroup->addAction(fpOff);
  fpGroup->addAction(fpAdaptive);
  fpGroup->addAction(fpDraft);

  QObject::connect(fpOff, &QAction::triggered, this, [this]() {
    if (auto *svc = ArtifactProjectService::instance())
      svc->setPreviewQualityPreset(PreviewQualityPreset::Final);
  });
  QObject::connect(fpAdaptive, &QAction::triggered, this, [this]() {
    if (auto *svc = ArtifactProjectService::instance())
      svc->setPreviewQualityPreset(PreviewQualityPreset::Preview);
  });
  QObject::connect(fpDraft, &QAction::triggered, this, [this]() {
    if (auto *svc = ArtifactProjectService::instance())
      svc->setPreviewQualityPreset(PreviewQualityPreset::Draft);
  });

  impl_->fastPreviewBtn_->setMenu(fastPreviewMenu);

  // HDR / SDR display mode.  The renderer reads this setting when the swap
  // chain is created; changing it here recreates the active VP target.
  impl_->hdrDisplayBtn_ = new QToolButton(impl_->bottomBar_);
  impl_->hdrDisplayBtn_->setPopupMode(QToolButton::InstantPopup);
  impl_->hdrDisplayBtn_->setAccessibleName(QStringLiteral("HDR display mode"));
  auto *hdrMenu = new QMenu(this);
  polishEditorMenu(hdrMenu, this);
  QAction *sdrAct = hdrMenu->addAction(QStringLiteral("SDR (sRGB)"));
  QAction *hdrAct = hdrMenu->addAction(QStringLiteral("HDR (scRGB)"));
  sdrAct->setCheckable(true);
  hdrAct->setCheckable(true);
  auto *hdrGroup = new QActionGroup(hdrMenu);
  hdrGroup->setExclusive(true);
  hdrGroup->addAction(sdrAct);
  hdrGroup->addAction(hdrAct);
  QObject::connect(sdrAct, &QAction::triggered, this, [this]() {
    Artifact::RenderConfig::setHDRDisplayEnabled(false);
    impl_->refreshHDRDisplayState();
    if (impl_->renderController_) {
      impl_->renderController_->recreateSwapChain(this);
    }
  });
  QObject::connect(hdrAct, &QAction::triggered, this, [this]() {
    Artifact::RenderConfig::setHDRDisplayEnabled(true);
    impl_->refreshHDRDisplayState();
    if (impl_->renderController_) {
      impl_->renderController_->recreateSwapChain(this);
    }
  });
  impl_->hdrDisplayBtn_->setMenu(hdrMenu);
  const bool hdrInitiallyEnabled = Artifact::RenderConfig::hdrDisplayEnabled();
  sdrAct->setChecked(!hdrInitiallyEnabled);
  hdrAct->setChecked(hdrInitiallyEnabled);
  impl_->refreshHDRDisplayState();

  // Display Options Button (Background / Grid / Guides)
  impl_->displayOptionsBtn_ = new QToolButton(impl_->bottomBar_);
  impl_->displayOptionsBtn_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/viewmenu_panels.svg")));
  impl_->displayOptionsBtn_->setToolTip(
      "Choose background, grid, and guide options");
  impl_->displayOptionsBtn_->setAccessibleName(QStringLiteral("Display options"));
  impl_->displayOptionsBtn_->setAccessibleDescription(QStringLiteral("Choose background, grid, and guide options"));
  impl_->displayOptionsBtn_->setPopupMode(QToolButton::InstantPopup);
  {
    QPalette pal = impl_->displayOptionsBtn_->palette();
    pal.setColor(QPalette::ButtonText, QColor(theme.textColor));
    impl_->displayOptionsBtn_->setPalette(pal);
  }

  auto *displayMenu = new QMenu(this);
  polishEditorMenu(displayMenu, this);
  QAction *solidBgAct = displayMenu->addAction("Solid");
  QAction *solidColorAct = displayMenu->addAction("Solid Color...");
  QAction *checkerboardAct = displayMenu->addAction("Checkerboard");
  auto *checkerboardSizeMenu = displayMenu->addMenu("Checkerboard Size");
  polishEditorMenu(checkerboardSizeMenu, this);
  QAction *mayaBgAct = displayMenu->addAction("Maya Gradient");
  auto *bgGroup = new QActionGroup(displayMenu);
  bgGroup->setExclusive(true);
  bgGroup->addAction(solidBgAct);
  bgGroup->addAction(checkerboardAct);
  bgGroup->addAction(mayaBgAct);
  QAction *gridAct = displayMenu->addAction("Grid");
  QAction *guidesAct = displayMenu->addAction("Guides");
  QAction *safeMarginsAct = displayMenu->addAction("Safe Area");
  QAction *originAct = displayMenu->addAction("Origin");
  QAction *anchorCenterAct = displayMenu->addAction("Anchor / Center");
  QAction *cameraOverlayAct = displayMenu->addAction("Camera Frustum");
  QAction *densityHeatmapAct = displayMenu->addAction("Density Heatmap");
  QAction *layerChromeAct = displayMenu->addAction("Layer Controls");
  QAction *lockViewAct = displayMenu->addAction("Lock View to Selected");
  auto *motionSketchMenu = displayMenu->addMenu("Motion Sketch");
  polishEditorMenu(motionSketchMenu, this);
  QAction *sketchPressureOpacityAct =
      motionSketchMenu->addAction("Pen Pressure to Opacity");
  auto *onionMenu = displayMenu->addMenu("Onion Skin");
  polishEditorMenu(onionMenu, this);
  QAction *onionEnableAct = onionMenu->addAction("Enable");
  auto *onionFrameMenu = onionMenu->addMenu("Frame Count");
  polishEditorMenu(onionFrameMenu, this);
  auto *onionOpacityMenu = onionMenu->addMenu("Opacity");
  polishEditorMenu(onionOpacityMenu, this);
  displayMenu->addSeparator();
  QAction *loadReferenceImageAct =
      displayMenu->addAction("Load Reference Image...");
  QAction *showReferenceImageAct =
      displayMenu->addAction("Show Reference Image");
  QAction *clearReferenceImageAct =
      displayMenu->addAction("Clear Reference Image");
  QAction *colorSamplerAct =
      displayMenu->addAction("Color Sampler (Info Palette)");
  QAction *autoColorPaletteAct =
      displayMenu->addAction("Auto Color Palette");
  displayMenu->addSeparator();
  QAction *gpuBlendAct = displayMenu->addAction("GPU Blend Path");
  impl_->densityHeatmapAction_ = densityHeatmapAct;
  const std::array<float, 8> checkerboardSizes{
      8.0f, 12.0f, 16.0f, 24.0f, 32.0f, 48.0f, 64.0f, 96.0f};
  auto *checkerboardSizeGroup = new QActionGroup(displayMenu);
  checkerboardSizeGroup->setExclusive(true);
  checkerboardAct->setCheckable(true);
  gridAct->setCheckable(true);
  guidesAct->setCheckable(true);
  safeMarginsAct->setCheckable(true);
  originAct->setCheckable(true);
  anchorCenterAct->setCheckable(true);
  cameraOverlayAct->setCheckable(true);
  cameraOverlayAct->setShortcut(
      ArtifactCore::ShortcutBindings::instance().shortcut(
          ArtifactCore::ShortcutId::ViewToggleCameraFrustum));
  cameraOverlayAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
  cameraOverlayAct->setToolTip(
      QStringLiteral("Toggle the camera frustum overlay (%1)")
          .arg(ArtifactCore::ShortcutBindings::instance().shortcutText(
              ArtifactCore::ShortcutId::ViewToggleCameraFrustum)));
  densityHeatmapAct->setCheckable(true);
  layerChromeAct->setCheckable(true);
  layerChromeAct->setChecked(impl_->layerChromeVisible_);
  impl_->layerChromeAction_ = layerChromeAct;
  lockViewAct->setCheckable(true);
  lockViewAct->setChecked(impl_->lockViewToSelection_);
  impl_->lockViewAction_ = lockViewAct;
  onionEnableAct->setCheckable(true);
  showReferenceImageAct->setCheckable(true);
  colorSamplerAct->setCheckable(true);
  autoColorPaletteAct->setCheckable(true);
  gpuBlendAct->setCheckable(true);
  anchorCenterAct->setToolTip(
      QStringLiteral("Show the selected layer anchor point and center point"));
  densityHeatmapAct->setToolTip(
      QStringLiteral("Show a grid-based visual density heatmap on the composition"));
  layerChromeAct->setToolTip(
      QStringLiteral("Show or hide the layer-specific controls in the top chrome"));
  lockViewAct->setToolTip(
      QStringLiteral("Keep the viewport centered on the selected layer"));
  onionEnableAct->setToolTip(
      QStringLiteral("Overlay captured previous frames over the current viewport"));
  sketchPressureOpacityAct->setCheckable(true);
  sketchPressureOpacityAct->setToolTip(
      QStringLiteral("Convert pen pressure recorded by the Motion Sketch tool into "
                     "keyframes on the layer's Opacity property"));
  showReferenceImageAct->setToolTip(
      QStringLiteral("Show the loaded reference image over the viewport"));
  clearReferenceImageAct->setToolTip(
      QStringLiteral("Remove the current viewport reference image"));
  colorSamplerAct->setToolTip(
      QStringLiteral("Show the cursor-under color as RGB / HSL / HEX / coordinates"));
  autoColorPaletteAct->setToolTip(
      QStringLiteral("Extract dominant colors from the reference image and show a generated harmony palette"));
  gpuBlendAct->setToolTip(
      QStringLiteral("Enable the compute-shader blend path when the composition needs masks, non-normal blending, or rasterizer effects"));
  gpuBlendAct->setStatusTip(
      QStringLiteral("Toggle the experimental GPU blend path"));
  onionEnableAct->setCheckable(true);
  onionEnableAct->setChecked(false);
  onionFrameMenu->clear();
  onionOpacityMenu->clear();
  auto *onionFrameGroup = new QActionGroup(onionFrameMenu);
  onionFrameGroup->setExclusive(true);
  for (int count = 1; count <= 5; ++count) {
    QAction *countAct = onionFrameMenu->addAction(QStringLiteral("%1 frame%2")
                                                      .arg(count)
                                                      .arg(count == 1 ? "" : "s"));
    countAct->setCheckable(true);
    countAct->setData(count);
    onionFrameGroup->addAction(countAct);
  }
  auto *onionOpacityGroup = new QActionGroup(onionOpacityMenu);
  onionOpacityGroup->setExclusive(true);
  for (int opacity : {10, 20, 30, 40, 50, 60, 70, 80}) {
    QAction *opacityAct =
        onionOpacityMenu->addAction(QStringLiteral("%1%").arg(opacity));
    opacityAct->setCheckable(true);
    opacityAct->setData(opacity);
    onionOpacityGroup->addAction(opacityAct);
  }
  showReferenceImageAct->setEnabled(false);
  clearReferenceImageAct->setEnabled(false);
  autoColorPaletteAct->setEnabled(false);
  for (const float size : checkerboardSizes) {
    QAction *sizeAct = checkerboardSizeMenu->addAction(
        QStringLiteral("%1 px").arg(QString::number(size, 'f', 0)));
    sizeAct->setCheckable(true);
    sizeAct->setData(size);
    checkerboardSizeGroup->addAction(sizeAct);
    QObject::connect(sizeAct, &QAction::triggered, this, [this, size]() {
      if (impl_->renderController_) {
        impl_->renderController_->setCheckerboardSize(size);
        impl_->forEachActiveSecondaryController(
            [size](CompositionRenderController *controller) {
              controller->setCheckerboardSize(size);
            });
        if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
          settings->setCompositionCheckerboardSize(size);
        }
      }
    });
  }
  impl_->displayOptionsBtn_->setMenu(displayMenu);

  // Connect actions
  QObject::connect(solidBgAct, &QAction::triggered, this, [this]() {
    if (impl_->renderController_) {
      impl_->renderController_->setCompositionBackgroundMode(
          static_cast<int>(CompositionBackgroundMode::Solid));
      impl_->forEachActiveSecondaryController(
          [](CompositionRenderController *controller) {
            controller->setCompositionBackgroundMode(
                static_cast<int>(CompositionBackgroundMode::Solid));
          });
      if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
        settings->setCompositionBackgroundMode(
            static_cast<int>(CompositionBackgroundMode::Solid));
      }
    }
  });
  QObject::connect(solidColorAct, &QAction::triggered, this, [this]() {
    if (!impl_->renderController_) {
      return;
    }
    const FloatColor initial = impl_->renderController_->clearColor();
    ArtifactWidgets::FloatColorPicker picker(this);
    picker.setColor(initial);
    picker.setInitialColor(initial);
    Artifact::configureFloatColorPicker(&picker, Artifact::ColorSelectionPurpose::Edit);
    if (picker.exec() == QDialog::Accepted) {
      const FloatColor chosen = picker.getColor();
      impl_->renderController_->setClearColor(chosen);
      impl_->renderController_->setCompositionBackgroundMode(
          static_cast<int>(CompositionBackgroundMode::Solid));
      impl_->forEachActiveSecondaryController(
          [&chosen](CompositionRenderController *controller) {
            controller->setClearColor(chosen);
            controller->setCompositionBackgroundMode(
                static_cast<int>(CompositionBackgroundMode::Solid));
          });
      if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
        settings->setCompositionBackgroundMode(
            static_cast<int>(CompositionBackgroundMode::Solid));
      }
    }
  });
  QObject::connect(checkerboardAct, &QAction::triggered, this, [this]() {
    if (impl_->renderController_) {
      impl_->renderController_->setCompositionBackgroundMode(
          static_cast<int>(CompositionBackgroundMode::Checkerboard));
      impl_->forEachActiveSecondaryController(
          [](CompositionRenderController *controller) {
            controller->setCompositionBackgroundMode(
                static_cast<int>(CompositionBackgroundMode::Checkerboard));
          });
      if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
        settings->setCompositionBackgroundMode(
            static_cast<int>(CompositionBackgroundMode::Checkerboard));
      }
    }
  });
  QObject::connect(mayaBgAct, &QAction::triggered, this, [this]() {
    if (impl_->renderController_) {
      impl_->renderController_->setCompositionBackgroundMode(
          static_cast<int>(CompositionBackgroundMode::MayaGradient));
      impl_->forEachActiveSecondaryController(
          [](CompositionRenderController *controller) {
            controller->setCompositionBackgroundMode(
                static_cast<int>(CompositionBackgroundMode::MayaGradient));
          });
      if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
        settings->setCompositionBackgroundMode(
            static_cast<int>(CompositionBackgroundMode::MayaGradient));
      }
    }
  });
  QObject::connect(gridAct, &QAction::toggled, this, [this](bool checked) {
    if (impl_->renderController_) {
      impl_->renderController_->setShowGrid(checked);
      impl_->forEachActiveSecondaryController(
          [checked](CompositionRenderController *controller) {
            controller->setShowGrid(checked);
          });
      if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
        settings->setCompositionShowGrid(checked);
      }
    }
  });
  QObject::connect(guidesAct, &QAction::toggled, this, [this](bool checked) {
    if (impl_->renderController_) {
      impl_->renderController_->setShowGuides(checked);
      impl_->forEachActiveSecondaryController(
          [checked](CompositionRenderController *controller) {
            controller->setShowGuides(checked);
          });
      if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
        settings->setCompositionShowGuides(checked);
      }
    }
  });
  QObject::connect(safeMarginsAct, &QAction::toggled, this,
                   [this](bool checked) {
                     if (impl_->renderController_) {
                       impl_->renderController_->setShowSafeMargins(checked);
                       impl_->forEachActiveSecondaryController(
                           [checked](CompositionRenderController *controller) {
                             controller->setShowSafeMargins(checked);
                           });
                       if (auto *settings =
                               ArtifactCore::ArtifactAppSettings::instance()) {
                         settings->setCompositionShowSafeMargins(checked);
                       }
                     }
                   });
  QObject::connect(originAct, &QAction::toggled, this,
                   [this](bool checked) {
                     if (impl_->renderController_) {
                       impl_->renderController_->setShowOriginOverlay(checked);
                       impl_->forEachActiveSecondaryController(
                           [checked](CompositionRenderController *controller) {
                             controller->setShowOriginOverlay(checked);
                           });
                     }
                   });
  QObject::connect(anchorCenterAct, &QAction::toggled, this,
                   [this](bool checked) {
                     if (impl_->renderController_) {
                       impl_->renderController_->setShowAnchorCenterOverlay(checked);
                       impl_->forEachActiveSecondaryController(
                           [checked](CompositionRenderController *controller) {
                             controller->setShowAnchorCenterOverlay(checked);
                           });
                       if (auto *settings =
                               ArtifactCore::ArtifactAppSettings::instance()) {
                         settings->setCompositionShowAnchorCenterOverlay(
                             checked);
                       }
                     }
                   });
  QObject::connect(cameraOverlayAct, &QAction::toggled, this,
                   [this](bool checked) {
                     if (impl_->renderController_) {
                       impl_->renderController_->setShowCameraFrustumOverlay(checked);
                       impl_->forEachActiveSecondaryController(
                           [checked](CompositionRenderController *controller) {
                             controller->setShowCameraFrustumOverlay(checked);
                           });
                       if (auto *settings =
                               ArtifactCore::ArtifactAppSettings::instance()) {
                         settings->setCompositionShowCameraFrustumOverlay(
                             checked);
                       }
                     }
                   });
  QObject::connect(densityHeatmapAct, &QAction::toggled, this,
                   [this](bool checked) {
                     if (impl_->renderController_) {
                       impl_->renderController_->setShowDensityHeatmapOverlay(
                           checked);
                       impl_->forEachActiveSecondaryController(
                           [checked](CompositionRenderController *controller) {
                             controller->setShowDensityHeatmapOverlay(checked);
                           });
                       if (auto *settings =
                               ArtifactCore::ArtifactAppSettings::instance()) {
                         settings->setCompositionShowDensityHeatmapOverlay(
                             checked);
                       }
                     }
                   });
  QObject::connect(layerChromeAct, &QAction::toggled, this,
                   [this](bool checked) {
                     if (!impl_) {
                       return;
                     }
                     impl_->layerChromeVisible_ = checked;
    this->refreshEnabledState();
                   });
  QObject::connect(lockViewAct, &QAction::toggled, this,
                   [this](bool checked) {
                     if (!impl_) {
                       return;
                     }
                     impl_->lockViewToSelection_ = checked;
                     if (checked) {
                       if (auto *controller = impl_->activeRenderController()) {
                         controller->focusSelectedLayer();
                       }
                      }
                      this->refreshEnabledState();
                    });
  QObject::connect(onionEnableAct, &QAction::toggled, this, [this](bool checked) {
    if (!impl_) {
      return;
    }
    if (auto *controller = impl_->renderController_) {
      controller->setShowOnionSkin(checked);
    }
    impl_->forEachActiveSecondaryController(
        [checked](CompositionRenderController *controller) {
          controller->setShowOnionSkin(checked);
        });
                       this->refreshEnabledState();
  });
  QObject::connect(sketchPressureOpacityAct, &QAction::toggled, this,
                   [this](bool checked) {
                     if (auto *motionSketch =
                             ArtifactApplicationManager::instance()
                                 ? ArtifactApplicationManager::instance()
                                       ->motionSketchTool()
                                 : nullptr) {
                       motionSketch->setPressureAffectsOpacity(checked);
                     }
                     ArtifactCore::LayeredConfigStore::instance().setValue(
                         QStringLiteral(
                             "Viewport/MotionSketch/PressureAffectsOpacity"),
                         checked);
                   });
  for (QAction *action : onionFrameMenu->actions()) {
    QObject::connect(action, &QAction::triggered, this, [this, action]() {
      if (!impl_) {
        return;
      }
      const int count = action->data().toInt();
      if (auto *controller = impl_->renderController_) {
        controller->setOnionSkinFrameCount(count);
      }
      impl_->forEachActiveSecondaryController(
          [count](CompositionRenderController *controller) {
            controller->setOnionSkinFrameCount(count);
          });
       this->refreshEnabledState();
    });
  }
  for (QAction *action : onionOpacityMenu->actions()) {
    QObject::connect(action, &QAction::triggered, this, [this, action]() {
      if (!impl_) {
        return;
      }
      const int opacity = action->data().toInt();
      if (auto *controller = impl_->renderController_) {
        controller->setOnionSkinOpacity(opacity);
      }
      impl_->forEachActiveSecondaryController(
          [opacity](CompositionRenderController *controller) {
            controller->setOnionSkinOpacity(opacity);
          });
       this->refreshEnabledState();
    });
  }
  QObject::connect(loadReferenceImageAct, &QAction::triggered, this,
                   [this, showReferenceImageAct, clearReferenceImageAct,
                    autoColorPaletteAct]() {
                     if (!impl_->renderController_) {
                       return;
                     }
                     const QString filePath = QFileDialog::getOpenFileName(
                         this, QStringLiteral("Reference Image を選択"),
                         QString(),
                         QStringLiteral("Images (*.png *.jpg *.jpeg *.bmp *.gif *.webp *.tif *.tiff);;All Files (*.*)"));
                     if (filePath.isEmpty()) {
                       return;
                     }
                     QImageReader reader(filePath);
                     if (!reader.canRead()) {
                       QMessageBox::warning(
                           this, QStringLiteral("Reference Image"),
                           QStringLiteral("画像を読み込めませんでした。"));
                       return;
                     }
                     const QImage image = reader.read();
                     if (image.isNull()) {
                       QMessageBox::warning(
                           this, QStringLiteral("Reference Image"),
                           QStringLiteral("画像を読み込めませんでした。"));
                       return;
                     }
                     impl_->renderController_->setReferenceOverlayImage(image);
                     impl_->forEachActiveSecondaryController(
                         [&image](CompositionRenderController *controller) {
                           controller->setReferenceOverlayImage(image);
                         });
                     showReferenceImageAct->setEnabled(true);
                     clearReferenceImageAct->setEnabled(true);
                     autoColorPaletteAct->setEnabled(true);
                     showReferenceImageAct->setChecked(true);
                   });
  QObject::connect(showReferenceImageAct, &QAction::toggled, this,
                   [this](bool checked) {
                     if (impl_->renderController_) {
                       impl_->renderController_->setShowReferenceOverlay(
                           checked);
                       impl_->forEachActiveSecondaryController(
                           [checked](CompositionRenderController *controller) {
                           controller->setShowReferenceOverlay(checked);
                         });
                     }
                   });
  QObject::connect(colorSamplerAct, &QAction::toggled, this,
                   [this](bool checked) {
                     if (impl_->renderController_) {
                       impl_->renderController_->setShowColorSamplerOverlay(
                           checked);
                       impl_->forEachActiveSecondaryController(
                           [checked](CompositionRenderController *controller) {
                             controller->setShowColorSamplerOverlay(checked);
                           });
                     }
                   });
  QObject::connect(autoColorPaletteAct, &QAction::toggled, this,
                   [this](bool checked) {
                     if (impl_->renderController_) {
                       impl_->renderController_->setShowAutoColorPaletteOverlay(
                           checked);
                       impl_->forEachActiveSecondaryController(
                           [checked](CompositionRenderController *controller) {
                             controller->setShowAutoColorPaletteOverlay(
                                 checked);
                           });
                       if (checked &&
                           !impl_->renderController_->hasReferenceOverlayImage()) {
                         QMessageBox::information(
                             this, QStringLiteral("Auto Color Palette"),
                             QStringLiteral("Reference Image Overlay を読み込むと、支配色抽出と調和パレット生成を表示できます。"));
                       }
                     }
                   });
  QObject::connect(clearReferenceImageAct, &QAction::triggered, this,
                   [this, showReferenceImageAct, clearReferenceImageAct,
                    autoColorPaletteAct]() {
                     if (!impl_->renderController_) {
                       return;
                     }
                     impl_->renderController_->clearReferenceOverlayImage();
                     impl_->forEachActiveSecondaryController(
                         [](CompositionRenderController *controller) {
                           controller->clearReferenceOverlayImage();
                         });
                     const QSignalBlocker blocker(showReferenceImageAct);
                     showReferenceImageAct->setChecked(false);
                     showReferenceImageAct->setEnabled(false);
                     clearReferenceImageAct->setEnabled(false);
                     {
                       const QSignalBlocker paletteBlocker(autoColorPaletteAct);
                       autoColorPaletteAct->setChecked(false);
                       autoColorPaletteAct->setEnabled(false);
                     }
                   });
  QObject::connect(gpuBlendAct, &QAction::toggled, this, [this](bool checked) {
    if (impl_->renderController_) {
      impl_->renderController_->setGpuBlendEnabled(checked);
      impl_->forEachActiveSecondaryController(
          [checked](CompositionRenderController *controller) {
            controller->setGpuBlendEnabled(checked);
          });
    }
  });

  impl_->shadingButton_ = new QToolButton(impl_->bottomBar_);
  impl_->shadingButton_->setText(impl_->viewportChannelDisplayLabel());
  impl_->shadingButton_->setToolTip(impl_->shadingButtonTooltip());
  impl_->shadingButton_->setAccessibleName(QStringLiteral("Viewport shading"));
  impl_->shadingButton_->setAccessibleDescription(QStringLiteral("Choose viewport channel and shading display"));
  impl_->shadingButton_->setPopupMode(QToolButton::InstantPopup);
  {
    QPalette pal = impl_->shadingButton_->palette();
    pal.setColor(QPalette::ButtonText, QColor(theme.textColor));
    impl_->shadingButton_->setPalette(pal);
  }
  auto *shadingMenu = new ViewportStateMenu(this);
  polishEditorMenu(shadingMenu, this);
  auto *channelGroup = new QActionGroup(shadingMenu);
  channelGroup->setExclusive(true);
  const auto addChannelAction = [&](const QString &text,
                                    ViewportChannelDisplayMode mode,
                                    bool checked) {
    QAction *action = shadingMenu->addAction(text);
    action->setCheckable(true);
    action->setChecked(checked);
    channelGroup->addAction(action);
    QObject::connect(action, &QAction::triggered, this, [this, mode]() {
      if (impl_) {
        impl_->setViewportChannelDisplayMode(this, mode);
      }
      if (mode == ViewportChannelDisplayMode::Color ||
          mode == ViewportChannelDisplayMode::Alpha) {
        if (auto *app = Artifact::ApplicationService::instance()) {
          if (auto *toolService = app->toolService()) {
            const DisplayMode serviceMode =
                mode == ViewportChannelDisplayMode::Alpha
                    ? DisplayMode::Alpha
                    : DisplayMode::Color;
            toolService->setDisplayMode(serviceMode);
            impl_->lastToolServiceDisplayMode_ = serviceMode;
          }
        }
      }
    });
    return action;
  };
  QAction *channelColorAct =
      addChannelAction(QStringLiteral("Color"), ViewportChannelDisplayMode::Color, true);
  QAction *channelAlphaAct =
      addChannelAction(QStringLiteral("Alpha"), ViewportChannelDisplayMode::Alpha, false);
  QAction *channelColorAlphaAct =
      addChannelAction(QStringLiteral("RGB + Alpha"), ViewportChannelDisplayMode::ColorAlpha, false);
  QAction *channelRedAct =
      addChannelAction(QStringLiteral("Red"), ViewportChannelDisplayMode::Red, false);
  QAction *channelGreenAct =
      addChannelAction(QStringLiteral("Green"), ViewportChannelDisplayMode::Green, false);
  QAction *channelBlueAct =
      addChannelAction(QStringLiteral("Blue"), ViewportChannelDisplayMode::Blue, false);
  channelColorAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_2));
  channelAlphaAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_3));
  channelColorAlphaAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_4));
  channelRedAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_5));
  channelGreenAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_6));
  channelBlueAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_7));
  for (QAction *action :
       {channelColorAct, channelAlphaAct, channelColorAlphaAct,
        channelRedAct, channelGreenAct, channelBlueAct}) {
    action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
  }
  shadingMenu->addSeparator();
  QAction *channelDepthAct =
      addChannelAction(QStringLiteral("Depth"), ViewportChannelDisplayMode::Depth, false);
  QAction *channelEmissionAct =
      addChannelAction(QStringLiteral("Emission"), ViewportChannelDisplayMode::Emission, false);
  QAction *channelObjectIdAct =
      addChannelAction(QStringLiteral("Object ID"), ViewportChannelDisplayMode::ObjectId, false);
  channelObjectIdAct->setToolTip(
      QStringLiteral("Cryptomatte object IDs. Click a visible object to select its layer."));
  QAction *channelMaterialIdAct =
      addChannelAction(QStringLiteral("Material ID"), ViewportChannelDisplayMode::MaterialId, false);
  channelMaterialIdAct->setToolTip(
      QStringLiteral("Cryptomatte material IDs. Click a visible material to select its layer."));
  QAction *channelAlbedoAct =
      addChannelAction(QStringLiteral("Albedo"), ViewportChannelDisplayMode::Albedo, false);
  QAction *channelAlbedoRAct =
      addChannelAction(QStringLiteral("Albedo R"), ViewportChannelDisplayMode::AlbedoR, false);
  QAction *channelAlbedoGAct =
      addChannelAction(QStringLiteral("Albedo G"), ViewportChannelDisplayMode::AlbedoG, false);
  QAction *channelAlbedoBAct =
      addChannelAction(QStringLiteral("Albedo B"), ViewportChannelDisplayMode::AlbedoB, false);
  QAction *channelNormalAct =
      addChannelAction(QStringLiteral("Normal"), ViewportChannelDisplayMode::Normal, false);
  QAction *channelNormalXAct =
      addChannelAction(QStringLiteral("Normal X"), ViewportChannelDisplayMode::NormalX, false);
  QAction *channelNormalYAct =
      addChannelAction(QStringLiteral("Normal Y"), ViewportChannelDisplayMode::NormalY, false);
  QAction *channelNormalZAct =
      addChannelAction(QStringLiteral("Normal Z"), ViewportChannelDisplayMode::NormalZ, false);
  // View-space normals (remapped to 0..1) as RGB; the per-axis variants stay
  // menu-only so the numeric key run keeps reading as a single sequence.
  channelNormalAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_8));
  channelNormalAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
  QAction *channelVelocityAct =
      addChannelAction(QStringLiteral("Velocity"), ViewportChannelDisplayMode::Velocity, false);
  QAction *channelVelocityXAct =
      addChannelAction(QStringLiteral("Velocity X"), ViewportChannelDisplayMode::VelocityX, false);
  QAction *channelVelocityYAct =
      addChannelAction(QStringLiteral("Velocity Y"), ViewportChannelDisplayMode::VelocityY, false);
  QAction *channelPositionAct =
      addChannelAction(QStringLiteral("Position"), ViewportChannelDisplayMode::Position, false);
  QAction *channelPositionXAct =
      addChannelAction(QStringLiteral("Position X"), ViewportChannelDisplayMode::PositionX, false);
  QAction *channelPositionYAct =
      addChannelAction(QStringLiteral("Position Y"), ViewportChannelDisplayMode::PositionY, false);
  QAction *channelPositionZAct =
      addChannelAction(QStringLiteral("Position Z"), ViewportChannelDisplayMode::PositionZ, false);
  QAction *channelUvAct =
      addChannelAction(QStringLiteral("UV"), ViewportChannelDisplayMode::UV, false);
  QAction *channelUAct =
      addChannelAction(QStringLiteral("UV U"), ViewportChannelDisplayMode::U, false);
  QAction *channelVAct =
      addChannelAction(QStringLiteral("UV V"), ViewportChannelDisplayMode::V, false);
  shadingMenu->addSeparator();
  auto *qualityGroup = new QActionGroup(shadingMenu);
  qualityGroup->setExclusive(true);
  const auto addQualityAction = [&](const QString &text,
                                    PreviewQualityPreset preset,
                                    bool checked) {
    QAction *action = shadingMenu->addAction(text);
    action->setCheckable(true);
    action->setChecked(checked);
    qualityGroup->addAction(action);
    QObject::connect(action, &QAction::triggered, this, [preset]() {
      if (auto *svc = ArtifactProjectService::instance()) {
        svc->setPreviewQualityPreset(preset);
      }
    });
    return action;
  };
  QAction *qualityFullAct =
      addQualityAction(QStringLiteral("Full"), PreviewQualityPreset::Final, true);
  QAction *qualityHalfAct =
      addQualityAction(QStringLiteral("Half"), PreviewQualityPreset::Preview, false);
  QAction *qualityQuarterAct =
      addQualityAction(QStringLiteral("Quarter"), PreviewQualityPreset::Draft, false);
  // P1-4: viewport-wide shading mode for 3D mesh layers. Viewport-only
  // override; the checked state is initialized from the controller below.
  shadingMenu->addSeparator();
  auto *meshShadingGroup = new QActionGroup(shadingMenu);
  meshShadingGroup->setExclusive(true);
  const auto addMeshShadingAction = [this, shadingMenu, meshShadingGroup](
                                        const QString &text,
                                        CompositionViewportShadingMode mode,
                                        bool checked) {
    QAction *action = shadingMenu->addAction(text);
    action->setCheckable(true);
    action->setChecked(checked);
    action->setData(static_cast<int>(mode));
    meshShadingGroup->addAction(action);
    QObject::connect(action, &QAction::triggered, this, [this, mode]() {
      if (!impl_) {
        return;
      }
      if (auto *controller = impl_->renderController_) {
        controller->setViewportShadingMode(mode);
      }
      impl_->forEachActiveSecondaryController(
          [mode](CompositionRenderController *controller) {
            controller->setViewportShadingMode(mode);
      });
      impl_->refreshViewportStateLabels();
    });
    return action;
  };
  QAction *meshShadingShadedAct = addMeshShadingAction(
      QStringLiteral("Shaded"), CompositionViewportShadingMode::Shaded, true);
  QAction *meshShadingWireframeAct = addMeshShadingAction(
      QStringLiteral("Wireframe"), CompositionViewportShadingMode::Wireframe,
      false);
  QAction *meshShadingWireOnShadedAct = addMeshShadingAction(
      QStringLiteral("Wireframe on Shaded"),
      CompositionViewportShadingMode::WireframeOnShaded, false);
  QAction *meshShadingBoundsAct = shadingMenu->addAction(
      QStringLiteral("Bounding Box"));
  meshShadingBoundsAct->setCheckable(true);
  meshShadingBoundsAct->setData(
      static_cast<int>(CompositionViewportShadingMode::BoundingBox));
  meshShadingGroup->addAction(meshShadingBoundsAct);
  QAction *meshShadingRayTracedAct = shadingMenu->addAction(
      QStringLiteral("Ray Traced"));
  meshShadingRayTracedAct->setCheckable(true);
  meshShadingRayTracedAct->setData(
      static_cast<int>(CompositionViewportShadingMode::RayTraced));
  meshShadingGroup->addAction(meshShadingRayTracedAct);
  shadingMenu->addSeparator();
  // P1-14: display-only aspect mask presets. The menu applies its checked
  // preset from ViewportStateMenu::hideEvent without a signal connection.
  auto *aspectMaskMenu = new ViewportStateMenu(QStringLiteral("Aspect Mask"),
                                               shadingMenu);
  shadingMenu->addMenu(aspectMaskMenu);
  auto *aspectMaskGroup = new QActionGroup(aspectMaskMenu);
  aspectMaskGroup->setExclusive(true);
  const auto addAspectMaskAction = [this, aspectMaskMenu, aspectMaskGroup](
                                       const QString &text,
                                       CompositionViewportAspectMask mask,
                                       bool checked) {
    QAction *action = aspectMaskMenu->addAction(text);
    action->setCheckable(true);
    action->setChecked(checked);
    action->setData(static_cast<int>(mask));
    aspectMaskGroup->addAction(action);
    return action;
  };
  QAction *aspectMaskOffAct = addAspectMaskAction(
      QStringLiteral("Off"), CompositionViewportAspectMask::Off, true);
  QAction *aspectMaskSquareAct = addAspectMaskAction(
      QStringLiteral("1:1"), CompositionViewportAspectMask::Square, false);
  QAction *aspectMask43Act = addAspectMaskAction(
      QStringLiteral("4:3"), CompositionViewportAspectMask::FourByThree, false);
  QAction *aspectMask169Act = addAspectMaskAction(
      QStringLiteral("16:9"), CompositionViewportAspectMask::SixteenByNine, false);
  QAction *aspectMaskCineAct = addAspectMaskAction(
      QStringLiteral("2.39:1"), CompositionViewportAspectMask::Cinemascope, false);
  QAction *shadeGridAct = shadingMenu->addAction(QStringLiteral("Grid"));
  QAction *shadeGuidesAct = shadingMenu->addAction(QStringLiteral("Guides"));
  QAction *shadeSafeAreaAct = shadingMenu->addAction(QStringLiteral("Safe Area"));
  QAction *shadeMotionPathAct = shadingMenu->addAction(QStringLiteral("Motion Path"));
  QAction *shadeEffectHitboxAct =
      shadingMenu->addAction(QStringLiteral("Effect Hitbox"));
  QAction *shadeAnchorCenterAct =
      shadingMenu->addAction(QStringLiteral("Anchor / Center"));
  QAction *shadeCameraFrustumAct =
      shadingMenu->addAction(QStringLiteral("Camera Frustum"));
  QAction *shadeDensityHeatmapAct =
      shadingMenu->addAction(QStringLiteral("Density Heatmap"));
  QAction *shadeGizmoAct = shadingMenu->addAction(QStringLiteral("Gizmo"));
  QAction *shadeXRayAct = shadingMenu->addAction(QStringLiteral("X-Ray"));
  QAction *shadeIsolationAct =
      shadingMenu->addAction(QStringLiteral("Isolate Selected"));
  // P1-2: Ghosted context toggle. Applied from the shading menu hide
  // handler (no new signal/slot connection), like Backface Culling.
  QAction *shadeGhostedContextAct =
      shadingMenu->addAction(QStringLiteral("Ghosted Context"));
  // P1-7: mask path overlay kind toggles. The kinds themselves already
  // exist as LineDebugKind visibility state; these actions only expose
  // them in the shading menu and apply on menu hide.
  QAction *shadeMaskPathAct =
      shadingMenu->addAction(QStringLiteral("Mask Path"));
  QAction *shadeMaskHandleAct =
      shadingMenu->addAction(QStringLiteral("Mask Handle"));
  // P1-4: viewport-only backface culling. No ShortcutId yet (would require an
  // ArtifactCore interface change); the menu is the sole toggle for now.
  QAction *shadeBackfaceCullingAct =
      shadingMenu->addAction(QStringLiteral("Backface Culling"));
  for (QAction *action : {shadeGridAct, shadeGuidesAct, shadeSafeAreaAct,
                          shadeMotionPathAct, shadeEffectHitboxAct,
                          shadeAnchorCenterAct, shadeCameraFrustumAct,
                          shadeDensityHeatmapAct, shadeGizmoAct, shadeXRayAct,
                          shadeIsolationAct, shadeGhostedContextAct,
                          shadeMaskPathAct, shadeMaskHandleAct,
                          shadeBackfaceCullingAct}) {
    action->setCheckable(true);
  }
  impl_->xRayAction_ = shadeXRayAct;
  impl_->isolationAction_ = shadeIsolationAct;
  QObject::connect(shadeGridAct, &QAction::toggled, gridAct, &QAction::setChecked);
  QObject::connect(shadeGuidesAct, &QAction::toggled, guidesAct, &QAction::setChecked);
  QObject::connect(shadeSafeAreaAct, &QAction::toggled, safeMarginsAct,
                   &QAction::setChecked);
  QObject::connect(shadeMotionPathAct, &QAction::toggled, impl_->motionPathAction_,
                   &QAction::setChecked);
  QObject::connect(shadeEffectHitboxAct, &QAction::toggled,
                   impl_->effectHitboxAction_, &QAction::setChecked);
  QObject::connect(shadeAnchorCenterAct, &QAction::toggled, anchorCenterAct,
                   &QAction::setChecked);
  QObject::connect(shadeCameraFrustumAct, &QAction::toggled, cameraOverlayAct,
                   &QAction::setChecked);
  QObject::connect(shadeDensityHeatmapAct, &QAction::toggled, densityHeatmapAct,
                   &QAction::setChecked);
  QObject::connect(shadeGizmoAct, &QAction::toggled, impl_->gizmoVisibleAction_,
                   &QAction::setChecked);
  QObject::connect(shadeXRayAct, &QAction::toggled, this, [this](bool checked) {
    if (!impl_) {
      return;
    }
    if (auto *controller = impl_->renderController_) {
      controller->setShowXRayOverlay(checked);
    }
    impl_->forEachActiveSecondaryController(
        [checked](CompositionRenderController *controller) {
          controller->setShowXRayOverlay(checked);
    });
    impl_->refreshViewportStateLabels();
  });
  shadeXRayAct->setShortcut(
      ArtifactCore::ShortcutBindings::instance().shortcut(
          ArtifactCore::ShortcutId::ViewToggleXRay));
  shadeXRayAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
  shadeXRayAct->setToolTip(QStringLiteral("Toggle the X-Ray overlay for the selected layer (%1)")
                               .arg(ArtifactCore::ShortcutBindings::instance().shortcutText(
                                   ArtifactCore::ShortcutId::ViewToggleXRay)));
  // P1-4: X-Ray attenuation slider. Viewport-only display state stored on
  // the controller; the default keeps the previous 0.35 attenuation.
  {
    QWidget *xRayOpacityPanel = new QWidget(shadingMenu);
    xRayOpacityPanel->setObjectName(QStringLiteral("xRayOpacityPanel"));
    auto *row = new QHBoxLayout(xRayOpacityPanel);
    row->setContentsMargins(8, 2, 8, 2);
    auto *label = new QLabel(QStringLiteral("X-Ray Opacity"), xRayOpacityPanel);
    label->setMinimumWidth(72);
    row->addWidget(label);
    auto *slider = new QSlider(Qt::Horizontal, xRayOpacityPanel);
    slider->setRange(5, 100);
    slider->setSingleStep(1);
    slider->setPageStep(10);
    slider->setAccessibleName(QStringLiteral("X-Ray opacity"));
    slider->setAccessibleDescription(
        QStringLiteral("Opacity of non-selected layers while X-Ray is enabled"));
    slider->setToolTip(slider->accessibleDescription());
    auto *valueLabel = new QLabel(xRayOpacityPanel);
    valueLabel->setMinimumWidth(44);
    valueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    row->addWidget(slider, 1);
    row->addWidget(valueLabel);
    if (impl_->renderController_) {
      const float initialOpacity = impl_->renderController_->xRayOverlayOpacity();
      const int initialPercent =
          static_cast<int>(initialOpacity * 100.0f + 0.5f);
      slider->setValue(std::clamp(initialPercent, 5, 100));
    } else {
      slider->setValue(35);
    }
    valueLabel->setText(QStringLiteral("%1%").arg(slider->value()));
    const auto updateValueLabel = [slider, valueLabel]() {
      valueLabel->setText(QStringLiteral("%1%").arg(slider->value()));
    };
    QObject::connect(slider, &QSlider::valueChanged, this,
                     [this, updateValueLabel](int value) {
      updateValueLabel();
      if (!impl_) {
        return;
      }
      const float opacity = static_cast<float>(value) / 100.0f;
      if (auto *controller = impl_->renderController_) {
        controller->setXRayOverlayOpacity(opacity);
      }
      impl_->forEachActiveSecondaryController(
          [opacity](CompositionRenderController *controller) {
            controller->setXRayOverlayOpacity(opacity);
      });
      impl_->refreshViewportStateLabels();
    });
    QWidgetAction *xRayOpacityAction = new QWidgetAction(shadingMenu);
    xRayOpacityAction->setDefaultWidget(xRayOpacityPanel);
    shadingMenu->addAction(xRayOpacityAction);
    impl_->xRayOpacitySlider_ = slider;
  }
  // P1-2: Ghosted context attenuation slider. Mirrors the X-Ray panel
  // layout, but the value is applied from the shading menu hide handler
  // (see below) instead of a new valueChanged connection, following
  // the aspect-mask / backface-culling precedent in this menu.
  QSlider *ghostOpacitySlider = nullptr;
  {
    QWidget *ghostOpacityPanel = new QWidget(shadingMenu);
    ghostOpacityPanel->setObjectName(QStringLiteral("ghostOpacityPanel"));
    auto *row = new QHBoxLayout(ghostOpacityPanel);
    row->setContentsMargins(8, 2, 8, 2);
    auto *label = new QLabel(QStringLiteral("Ghost Opacity"), ghostOpacityPanel);
    label->setMinimumWidth(88);
    row->addWidget(label);
    auto *slider = new QSlider(Qt::Horizontal, ghostOpacityPanel);
    slider->setRange(5, 100);
    slider->setSingleStep(1);
    slider->setPageStep(10);
    slider->setAccessibleName(QStringLiteral("Ghosted context opacity"));
    slider->setAccessibleDescription(
        QStringLiteral("Opacity of non-selected layers while Ghosted Context is enabled"));
    slider->setToolTip(slider->accessibleDescription());
    auto *valueLabel = new QLabel(ghostOpacityPanel);
    valueLabel->setMinimumWidth(44);
    valueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    row->addWidget(slider, 1);
    row->addWidget(valueLabel);
    if (impl_->renderController_) {
      const float initialOpacity =
          impl_->renderController_->ghostedContextOpacity();
      const int initialPercent =
          static_cast<int>(initialOpacity * 100.0f + 0.5f);
      slider->setValue(std::clamp(initialPercent, 5, 100));
    } else {
      slider->setValue(35);
    }
    valueLabel->setText(QStringLiteral("%1%").arg(slider->value()));
    QWidgetAction *ghostOpacityAction = new QWidgetAction(shadingMenu);
    ghostOpacityAction->setDefaultWidget(ghostOpacityPanel);
    shadingMenu->addAction(ghostOpacityAction);
    ghostOpacitySlider = slider;
  }
  QObject::connect(shadeIsolationAct, &QAction::toggled, this,
                   [this](bool checked) {
                     if (!impl_) {
                       return;
                     }
                     if (auto *controller = impl_->renderController_) {
                       controller->setShowIsolationOverlay(checked);
                     }
                     impl_->forEachActiveSecondaryController(
                         [checked](CompositionRenderController *controller) {
                           controller->setShowIsolationOverlay(checked);
                      });
                      impl_->refreshViewportStateLabels();
                    });
  shadeIsolationAct->setShortcut(
      ArtifactCore::ShortcutBindings::instance().shortcut(
          ArtifactCore::ShortcutId::ViewToggleIsolation));
  shadeIsolationAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
  shadeIsolationAct->setToolTip(
      QStringLiteral("Toggle isolation mode to show only the selected layer (%1)")
          .arg(ArtifactCore::ShortcutBindings::instance().shortcutText(
              ArtifactCore::ShortcutId::ViewToggleIsolation)));
  shadeBackfaceCullingAct->setToolTip(
      QStringLiteral("Cull back faces of 3D meshes in this viewport only"));
  shadeGhostedContextAct->setToolTip(
      QStringLiteral("Dim layers other than the selected layer in this viewport only"));
  shadeMaskPathAct->setToolTip(
      QStringLiteral("Show mask path lines in this viewport"));
  shadeMaskHandleAct->setToolTip(
      QStringLiteral("Show mask handle lines in this viewport"));
  // P1-7: shape contour visibility mode submenu. Applied from its own
  // hide handler (aspect-mask pattern); Selected Layers preserves the
  // previous behavior.
  auto *shapeContourMenu = new ViewportStateMenu(QStringLiteral("Shape Contour"), shadingMenu);
  auto *shapeContourGroup = new QActionGroup(shapeContourMenu);
  shapeContourGroup->setExclusive(true);
  const CompositionShapeContourVisibilityMode initialContourMode =
      impl_->renderController_
          ? impl_->renderController_->shapeContourVisibilityMode()
          : CompositionShapeContourVisibilityMode::SelectedLayers;
  QAction *shapeContourSelectedAct = shapeContourMenu->addAction(
      QStringLiteral("Selected Layers"));
  shapeContourSelectedAct->setCheckable(true);
  shapeContourSelectedAct->setData(
      static_cast<int>(CompositionShapeContourVisibilityMode::SelectedLayers));
  shapeContourSelectedAct->setChecked(
      initialContourMode == CompositionShapeContourVisibilityMode::SelectedLayers);
  shapeContourGroup->addAction(shapeContourSelectedAct);
  QAction *shapeContourAlwaysAct =
      shapeContourMenu->addAction(QStringLiteral("Always"));
  shapeContourAlwaysAct->setCheckable(true);
  shapeContourAlwaysAct->setData(
      static_cast<int>(CompositionShapeContourVisibilityMode::Always));
  shapeContourAlwaysAct->setChecked(
      initialContourMode == CompositionShapeContourVisibilityMode::Always);
  shapeContourGroup->addAction(shapeContourAlwaysAct);
  QAction *shapeContourNeverAct =
      shapeContourMenu->addAction(QStringLiteral("Never"));
  shapeContourNeverAct->setCheckable(true);
  shapeContourNeverAct->setData(
      static_cast<int>(CompositionShapeContourVisibilityMode::Never));
  shapeContourNeverAct->setChecked(
      initialContourMode == CompositionShapeContourVisibilityMode::Never);
  shapeContourGroup->addAction(shapeContourNeverAct);
  shadingMenu->addMenu(shapeContourMenu);
  shapeContourMenu->setHideHandler([this, shapeContourGroup]() {
    if (!impl_) {
      return;
    }
    QAction *action = shapeContourGroup->checkedAction();
    if (!action) {
      return;
    }
    const auto mode = static_cast<CompositionShapeContourVisibilityMode>(
        action->data().toInt());
    if (auto *controller = impl_->renderController_) {
      controller->setShapeContourVisibilityMode(mode);
    }
    impl_->forEachActiveSecondaryController(
        [mode](CompositionRenderController *controller) {
          controller->setShapeContourVisibilityMode(mode);
        });
    impl_->refreshViewportStateLabels();
  });
  aspectMaskMenu->setHideHandler([this, aspectMaskGroup]() {
    if (!impl_) {
      return;
    }
    QAction *action = aspectMaskGroup->checkedAction();
    if (!action) {
      return;
    }
    const auto mask = static_cast<CompositionViewportAspectMask>(
        action->data().toInt());
    if (auto *controller = impl_->renderController_) {
      controller->setViewportAspectMask(mask);
    }
    impl_->forEachActiveSecondaryController(
        [mask](CompositionRenderController *controller) {
          controller->setViewportAspectMask(mask);
        });
    impl_->refreshViewportStateLabels();
  });
  shadingMenu->setHideHandler(
      [this, meshShadingGroup, shadeBackfaceCullingAct, shadeGhostedContextAct,
       ghostOpacitySlider, shadeMaskPathAct, shadeMaskHandleAct]() {
        if (!impl_) {
          return;
        }
        if (QAction *action = meshShadingGroup->checkedAction()) {
          const auto mode = static_cast<CompositionViewportShadingMode>(
              action->data().toInt());
          if (auto *controller = impl_->renderController_) {
            controller->setViewportShadingMode(mode);
          }
          impl_->forEachActiveSecondaryController(
              [mode](CompositionRenderController *controller) {
                controller->setViewportShadingMode(mode);
              });
        }
        const bool cullingEnabled = shadeBackfaceCullingAct->isChecked();
        if (auto *controller = impl_->renderController_) {
          controller->setViewportBackfaceCulling(cullingEnabled);
        }
        impl_->forEachActiveSecondaryController(
            [cullingEnabled](CompositionRenderController *controller) {
              controller->setViewportBackfaceCulling(cullingEnabled);
            });
        // P1-2: Ghosted context toggle + attenuation, applied on hide
        // like the items above (no new signal/slot connection).
        const bool ghostedEnabled = shadeGhostedContextAct->isChecked();
        if (auto *controller = impl_->renderController_) {
          controller->setShowGhostedContext(ghostedEnabled);
          if (ghostOpacitySlider) {
            controller->setGhostedContextOpacity(
                static_cast<float>(ghostOpacitySlider->value()) / 100.0f);
          }
        }
        impl_->forEachActiveSecondaryController(
            [ghostedEnabled, ghostOpacitySlider](
                CompositionRenderController *controller) {
              controller->setShowGhostedContext(ghostedEnabled);
              if (ghostOpacitySlider) {
                controller->setGhostedContextOpacity(
                    static_cast<float>(ghostOpacitySlider->value()) / 100.0f);
              }
            });
        // P1-7: mask path/handle kind toggles ride the existing
        // LineDebugKind visibility state (already persisted by the
        // setter); this menu only drives it.
        const bool maskPathVisible = shadeMaskPathAct->isChecked();
        const bool maskHandleVisible = shadeMaskHandleAct->isChecked();
        if (auto *controller = impl_->renderController_) {
          controller->setLineDebugKindVisible(LineDebugKind::MaskPath,
                                              maskPathVisible);
          controller->setLineDebugKindVisible(LineDebugKind::MaskHandle,
                                              maskHandleVisible);
        }
        impl_->forEachActiveSecondaryController(
            [maskPathVisible, maskHandleVisible](
                CompositionRenderController *controller) {
              controller->setLineDebugKindVisible(LineDebugKind::MaskPath,
                                                  maskPathVisible);
              controller->setLineDebugKindVisible(LineDebugKind::MaskHandle,
                                                  maskHandleVisible);
            });
        impl_->refreshViewportStateLabels();
      });
  QObject::connect(gridAct, &QAction::toggled, shadeGridAct, &QAction::setChecked);
  QObject::connect(guidesAct, &QAction::toggled, shadeGuidesAct,
                   &QAction::setChecked);
  QObject::connect(safeMarginsAct, &QAction::toggled, shadeSafeAreaAct,
                   &QAction::setChecked);
  QObject::connect(impl_->motionPathAction_, &QAction::toggled, shadeMotionPathAct,
                   &QAction::setChecked);
  QObject::connect(impl_->effectHitboxAction_, &QAction::toggled,
                   shadeEffectHitboxAct, &QAction::setChecked);
  QObject::connect(anchorCenterAct, &QAction::toggled, shadeAnchorCenterAct,
                   &QAction::setChecked);
  QObject::connect(cameraOverlayAct, &QAction::toggled, shadeCameraFrustumAct,
                   &QAction::setChecked);
  QObject::connect(densityHeatmapAct, &QAction::toggled, shadeDensityHeatmapAct,
                   &QAction::setChecked);
  QObject::connect(impl_->gizmoVisibleAction_, &QAction::toggled, shadeGizmoAct,
                   &QAction::setChecked);
  impl_->shadingButton_->setMenu(shadingMenu);

  // Initialize checked state
  if (impl_->renderController_) {
    switch (static_cast<CompositionBackgroundMode>(
        impl_->renderController_->compositionBackgroundMode())) {
    case CompositionBackgroundMode::Solid:
      solidBgAct->setChecked(true);
      break;
    case CompositionBackgroundMode::Checkerboard:
      checkerboardAct->setChecked(true);
      break;
    case CompositionBackgroundMode::MayaGradient:
      mayaBgAct->setChecked(true);
      break;
    }
    gridAct->setChecked(impl_->renderController_->isShowGrid());
    guidesAct->setChecked(impl_->renderController_->isShowGuides());
    safeMarginsAct->setChecked(impl_->renderController_->isShowSafeMargins());
    originAct->setChecked(impl_->renderController_->isShowOriginOverlay());
    anchorCenterAct->setChecked(impl_->renderController_->isShowAnchorCenterOverlay());
    cameraOverlayAct->setChecked(impl_->renderController_->isShowCameraFrustumOverlay());
    densityHeatmapAct->setChecked(
        impl_->renderController_->isShowDensityHeatmapOverlay());
    if (impl_->layerChromeAction_) {
      impl_->layerChromeAction_->setText(impl_->layerChromeButtonLabel());
      impl_->layerChromeAction_->setChecked(impl_->layerChromeVisible_);
    }
    layerChromeAct->setChecked(impl_->layerChromeVisible_);
    if (impl_->lockViewAction_) {
      impl_->lockViewAction_->setText(impl_->lockViewButtonLabel());
      impl_->lockViewAction_->setChecked(impl_->lockViewToSelection_);
    }
    lockViewAct->setChecked(impl_->lockViewToSelection_);
    showReferenceImageAct->setChecked(
        impl_->renderController_->isShowReferenceOverlay());
    showReferenceImageAct->setEnabled(
        impl_->renderController_->hasReferenceOverlayImage());
    clearReferenceImageAct->setEnabled(
        impl_->renderController_->hasReferenceOverlayImage());
    colorSamplerAct->setChecked(
        impl_->renderController_->isShowColorSamplerOverlay());
    autoColorPaletteAct->setChecked(
        impl_->renderController_->isShowAutoColorPaletteOverlay());
    autoColorPaletteAct->setEnabled(
        impl_->renderController_->hasReferenceOverlayImage());
    gpuBlendAct->setChecked(impl_->renderController_->isGpuBlendEnabled());
    impl_->motionPathAction_->setChecked(
        impl_->renderController_->isShowMotionPathOverlay());
    impl_->effectHitboxAction_->setChecked(
        impl_->renderController_->isShowEffectHitboxOverlay());
    onionEnableAct->setChecked(impl_->renderController_->isShowOnionSkin());
    for (QAction *action : onionFrameMenu->actions()) {
      action->setChecked(action->data().toInt() ==
                         impl_->renderController_->onionSkinFrameCount());
    }
    for (QAction *action : onionOpacityMenu->actions()) {
      action->setChecked(action->data().toInt() ==
                         impl_->renderController_->onionSkinOpacity());
    }
    const float checkerboardSize = impl_->renderController_->checkerboardSize();
    for (QAction *action : checkerboardSizeMenu->actions()) {
      const float size = action->data().toFloat();
      action->setChecked(std::abs(size - checkerboardSize) <= 0.5f);
    }
    const auto channelMode = impl_->renderController_->viewportChannelDisplayMode();
    impl_->viewportChannelDisplayMode_ = channelMode;
    channelColorAct->setChecked(channelMode == ViewportChannelDisplayMode::Color);
    channelAlphaAct->setChecked(channelMode == ViewportChannelDisplayMode::Alpha);
    channelColorAlphaAct->setChecked(
        channelMode == ViewportChannelDisplayMode::ColorAlpha);
    channelRedAct->setChecked(channelMode == ViewportChannelDisplayMode::Red);
    channelGreenAct->setChecked(channelMode == ViewportChannelDisplayMode::Green);
    channelBlueAct->setChecked(channelMode == ViewportChannelDisplayMode::Blue);
    channelDepthAct->setChecked(channelMode == ViewportChannelDisplayMode::Depth);
    channelEmissionAct->setChecked(channelMode == ViewportChannelDisplayMode::Emission);
    channelObjectIdAct->setChecked(channelMode == ViewportChannelDisplayMode::ObjectId);
    channelMaterialIdAct->setChecked(channelMode == ViewportChannelDisplayMode::MaterialId);
    channelAlbedoAct->setChecked(channelMode == ViewportChannelDisplayMode::Albedo);
    channelAlbedoRAct->setChecked(channelMode == ViewportChannelDisplayMode::AlbedoR);
    channelAlbedoGAct->setChecked(channelMode == ViewportChannelDisplayMode::AlbedoG);
    channelAlbedoBAct->setChecked(channelMode == ViewportChannelDisplayMode::AlbedoB);
    channelNormalAct->setChecked(channelMode == ViewportChannelDisplayMode::Normal);
    channelNormalXAct->setChecked(channelMode == ViewportChannelDisplayMode::NormalX);
    channelNormalYAct->setChecked(channelMode == ViewportChannelDisplayMode::NormalY);
    channelNormalZAct->setChecked(channelMode == ViewportChannelDisplayMode::NormalZ);
    channelVelocityAct->setChecked(channelMode == ViewportChannelDisplayMode::Velocity);
    channelVelocityXAct->setChecked(channelMode == ViewportChannelDisplayMode::VelocityX);
    channelVelocityYAct->setChecked(channelMode == ViewportChannelDisplayMode::VelocityY);
    channelPositionAct->setChecked(channelMode == ViewportChannelDisplayMode::Position);
    channelPositionXAct->setChecked(channelMode == ViewportChannelDisplayMode::PositionX);
    channelPositionYAct->setChecked(channelMode == ViewportChannelDisplayMode::PositionY);
    channelPositionZAct->setChecked(channelMode == ViewportChannelDisplayMode::PositionZ);
    channelUvAct->setChecked(channelMode == ViewportChannelDisplayMode::UV);
    channelUAct->setChecked(channelMode == ViewportChannelDisplayMode::U);
    channelVAct->setChecked(channelMode == ViewportChannelDisplayMode::V);
    impl_->refreshViewportStateLabels();
    shadeGridAct->setChecked(gridAct->isChecked());
    shadeGuidesAct->setChecked(guidesAct->isChecked());
    shadeSafeAreaAct->setChecked(safeMarginsAct->isChecked());
    shadeMotionPathAct->setChecked(impl_->motionPathAction_->isChecked());
    shadeEffectHitboxAct->setChecked(impl_->effectHitboxAction_->isChecked());
    shadeAnchorCenterAct->setChecked(anchorCenterAct->isChecked());
    shadeCameraFrustumAct->setChecked(cameraOverlayAct->isChecked());
    shadeDensityHeatmapAct->setChecked(densityHeatmapAct->isChecked());
    if (impl_->gizmoVisibleAction_) {
      impl_->gizmoVisibleAction_->setChecked(
          impl_->renderController_->isShowGizmoOverlay());
      shadeGizmoAct->setChecked(impl_->gizmoVisibleAction_->isChecked());
    }
    shadeXRayAct->setChecked(impl_->renderController_->isShowXRayOverlay());
    if (impl_->xRayOpacitySlider_) {
      const float initialOpacity =
          impl_->renderController_->xRayOverlayOpacity();
      impl_->xRayOpacitySlider_->setValue(
          std::clamp(static_cast<int>(initialOpacity * 100.0f + 0.5f), 5, 100));
    }
    {
      const auto viewportShadingMode =
          impl_->renderController_->viewportShadingMode();
      meshShadingShadedAct->setChecked(
          viewportShadingMode == CompositionViewportShadingMode::Shaded);
      meshShadingWireframeAct->setChecked(
          viewportShadingMode == CompositionViewportShadingMode::Wireframe);
      meshShadingWireOnShadedAct->setChecked(
          viewportShadingMode == CompositionViewportShadingMode::WireframeOnShaded);
      meshShadingBoundsAct->setChecked(
          viewportShadingMode == CompositionViewportShadingMode::BoundingBox);
      meshShadingRayTracedAct->setChecked(
          viewportShadingMode == CompositionViewportShadingMode::RayTraced);
    }
    shadeIsolationAct->setChecked(
        impl_->renderController_->isShowIsolationOverlay());
    shadeBackfaceCullingAct->setChecked(
        impl_->renderController_->isViewportBackfaceCulling());
    shadeGhostedContextAct->setChecked(
        impl_->renderController_->isShowGhostedContext());
    shadeMaskPathAct->setChecked(
        impl_->renderController_->isLineDebugKindVisible(
            LineDebugKind::MaskPath));
    shadeMaskHandleAct->setChecked(
        impl_->renderController_->isLineDebugKindVisible(
            LineDebugKind::MaskHandle));
    {
      const auto contourMode =
          impl_->renderController_->shapeContourVisibilityMode();
      shapeContourSelectedAct->setChecked(
          contourMode == CompositionShapeContourVisibilityMode::SelectedLayers);
      shapeContourAlwaysAct->setChecked(
          contourMode == CompositionShapeContourVisibilityMode::Always);
      shapeContourNeverAct->setChecked(
          contourMode == CompositionShapeContourVisibilityMode::Never);
    }
    {
      const auto mask = impl_->renderController_->viewportAspectMask();
      aspectMaskOffAct->setChecked(mask == CompositionViewportAspectMask::Off);
      aspectMaskSquareAct->setChecked(mask == CompositionViewportAspectMask::Square);
      aspectMask43Act->setChecked(mask == CompositionViewportAspectMask::FourByThree);
      aspectMask169Act->setChecked(mask == CompositionViewportAspectMask::SixteenByNine);
      aspectMaskCineAct->setChecked(mask == CompositionViewportAspectMask::Cinemascope);
    }
    impl_->refreshViewportStateLabels();
  }

  impl_->cameraControlButton_ = new QToolButton(impl_->bottomBar_);
  impl_->cameraControlButton_->setText(QStringLiteral("Active Camera"));
  impl_->cameraControlButton_->setIcon(
      loadIconWithFallback(QStringLiteral("Studio/toolbar_tool_camera.svg")));
  impl_->cameraControlButton_->setMenu(viewPresetMenu);
  impl_->cameraControlButton_->setPopupMode(QToolButton::InstantPopup);
  impl_->cameraControlButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  impl_->cameraControlButton_->setToolTip(
      QStringLiteral("Viewport orientation and camera view"));
  impl_->cameraControlButton_->setAccessibleName(
      QStringLiteral("Viewport camera"));
  impl_->cameraControlButton_->setAccessibleDescription(
      QStringLiteral("Choose viewport orientation and camera view"));

  auto *bottomLayoutButton = new ViewportLayoutButton(impl_->bottomBar_);
  bottomLayoutButton->setText(impl_->viewportLayoutLabel());
  bottomLayoutButton->setAutoRaise(true);
  bottomLayoutButton->setFocusPolicy(Qt::StrongFocus);
  bottomLayoutButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  bottomLayoutButton->setToolTip(
      QStringLiteral("Cycle the viewport layout between 1, 2, and 4 views"));
  bottomLayoutButton->setAccessibleName(QStringLiteral("Viewport layout"));
  bottomLayoutButton->setAccessibleDescription(
      QStringLiteral("Cycle the viewport layout between one, two, and four views"));
  bottomLayoutButton->setActivatedCallback([this, setViewportLayout]() {
    if (impl_) setViewportLayout(impl_->nextViewportLayoutMode());
  });
  impl_->viewportLayoutButton_ = bottomLayoutButton;

  impl_->viewerTimecodeLabel_ = new QLabel(
      QStringLiteral("00:00:00:00"), impl_->bottomBar_);
  impl_->viewerTimecodeLabel_->setAlignment(Qt::AlignCenter);
  impl_->viewerTimecodeLabel_->setMinimumWidth(Accessibility::scaledSize(112));
  impl_->viewerTimecodeLabel_->setAccessibleDescription(
      QStringLiteral("Current composition timecode"));
  impl_->viewerTimecodeLabel_->setFrameShape(QFrame::StyledPanel);
  QFont timecodeFont = impl_->viewerTimecodeLabel_->font();
  timecodeFont.setStyleHint(QFont::Monospace);
  timecodeFont.setBold(true);
  impl_->viewerTimecodeLabel_->setFont(timecodeFont);
  {
    QPalette pal = impl_->viewerTimecodeLabel_->palette();
    pal.setColor(QPalette::WindowText, QColor(theme.accentColor));
    impl_->viewerTimecodeLabel_->setPalette(pal);
  }

  const auto makeTransportButton = [this](const QString &icon,
                                           const QString &tooltip) {
    auto *button = new ViewportLayoutButton(impl_->bottomBar_);
    button->setIcon(loadIconWithFallback(icon));
    button->setToolTip(tooltip);
    button->setAccessibleName(tooltip);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setFixedSize(Accessibility::scaledSize(28),
                         Accessibility::scaledSize(24));
    return button;
  };
  impl_->previousFrameButton_ = makeTransportButton(
      QStringLiteral("Studio/playback_previous.svg"),
      QStringLiteral("Previous frame"));
  impl_->playPauseButton_ = makeTransportButton(
      QStringLiteral("Studio/playback_play.svg"), QStringLiteral("Play"));
  impl_->nextFrameButton_ = makeTransportButton(
      QStringLiteral("Studio/playback_next.svg"), QStringLiteral("Next frame"));
  impl_->previousFrameButton_->setActivatedCallback([this]() {
    if (auto *playback = ArtifactPlaybackService::instance()) {
      playback->goToPreviousFrame();
      if (impl_) {
        impl_->syncViewerFrame(playback->currentFrame().framePosition());
      }
    }
  });
  impl_->playPauseButton_->setActivatedCallback([this]() {
    togglePlayPause();
    if (impl_) {
      if (auto *playback = ArtifactPlaybackService::instance()) {
        impl_->syncViewerFrame(playback->currentFrame().framePosition());
        impl_->syncPlaybackButtonState();
      }
    }
  });
  impl_->nextFrameButton_->setActivatedCallback([this]() {
    if (auto *playback = ArtifactPlaybackService::instance()) {
      playback->goToNextFrame();
      if (impl_) {
        impl_->syncViewerFrame(playback->currentFrame().framePosition());
      }
    }
  });

  bottomLayout->addWidget(impl_->zoomControlButton_);
  bottomLayout->addWidget(impl_->fitControlButton_);
  bottomLayout->addWidget(impl_->arrangeHudButton_);
  bottomLayout->addWidget(impl_->resolutionCombo_);
  bottomLayout->addWidget(impl_->refiningStatusLabel_);
  bottomLayout->addWidget(impl_->fastPreviewBtn_);
  bottomLayout->addWidget(impl_->hdrDisplayBtn_);
  bottomLayout->addWidget(impl_->shadingButton_);
  bottomLayout->addWidget(impl_->displayOptionsBtn_);
  bottomLayout->addStretch();
  bottomLayout->addWidget(impl_->cameraControlButton_);
  bottomLayout->addWidget(impl_->viewportLayoutButton_);
  bottomLayout->addWidget(impl_->viewerTimecodeLabel_);
  bottomLayout->addWidget(impl_->previousFrameButton_);
  bottomLayout->addWidget(impl_->playPauseButton_);
  bottomLayout->addWidget(impl_->nextFrameButton_);

  impl_->statusStrip_ = new QFrame(this);
  impl_->statusStrip_->setObjectName(QStringLiteral("compositionStatusStrip"));
  impl_->statusStrip_->setFixedHeight(Accessibility::scaledSize(22));
  impl_->statusStrip_->setFrameShape(QFrame::StyledPanel);
  impl_->statusStrip_->setFrameShadow(QFrame::Plain);
  impl_->statusStrip_->setAutoFillBackground(true);
  {
    QPalette pal = impl_->statusStrip_->palette();
    pal.setColor(QPalette::Window, QColor(theme.backgroundColor));
    pal.setColor(QPalette::WindowText, QColor(theme.textColor).darker(115));
    impl_->statusStrip_->setPalette(pal);
  }
  auto *statusLayout = new QHBoxLayout(impl_->statusStrip_);
  statusLayout->setContentsMargins(10, 0, 10, 0);
  statusLayout->setSpacing(12);
  impl_->statusResolutionLabel_ =
      new QLabel(QStringLiteral("— × —"), impl_->statusStrip_);
  impl_->statusFrameRateLabel_ =
      new QLabel(QStringLiteral("— fps"), impl_->statusStrip_);
  statusLayout->addWidget(impl_->statusResolutionLabel_);
  statusLayout->addWidget(impl_->statusFrameRateLabel_);
  statusLayout->addStretch(1);

  // Assembly
  mainLayout->addWidget(impl_->chromeStrip_);
  mainLayout->addWidget(impl_->topToolbar_);
  mainLayout->addWidget(impl_->viewportShell_, 1);
  mainLayout->addWidget(impl_->bottomBar_);
  mainLayout->addWidget(impl_->statusStrip_);
  impl_->topToolbar_->setAutoFillBackground(true);
  QPalette topPalette = impl_->topToolbar_->palette();
  topPalette.setColor(QPalette::Window, QColor(theme.secondaryBackgroundColor));
  topPalette.setColor(QPalette::Button, QColor(theme.secondaryBackgroundColor));
  topPalette.setColor(QPalette::WindowText, QColor(theme.textColor));
  impl_->topToolbar_->setPalette(topPalette);
  impl_->bottomBar_->setAutoFillBackground(true);
  QPalette bottomPalette = impl_->bottomBar_->palette();
  bottomPalette.setColor(QPalette::Window,
                         QColor(theme.secondaryBackgroundColor));
  bottomPalette.setColor(QPalette::WindowText, QColor(theme.textColor));
  impl_->bottomBar_->setPalette(bottomPalette);
  impl_->syncChromeSummary(this);
  impl_->applyViewportLayout();
  impl_->syncOverlayGeometry(this);
  QTimer::singleShot(0, this, [this]() {
    if (impl_) {
      impl_->syncOverlayGeometry(this);
      // Dock layouts settle after the editor constructor returns.  Re-run the
      // native viewport readiness pass at that point so the first swap chain
      // uses the actual center-pane dimensions rather than a transient size.
      impl_->forEachActiveViewport([](CompositionViewport *view, int) {
        if (view) {
          view->scheduleViewportReadinessCheck(
              QStringLiteral("editor-initial-layout"), 0);
        }
      });
    }
  });

  // Connections
  QObject::connect(impl_->resetAction_, &QAction::triggered, this,
                   &ArtifactCompositionEditor::resetView);
  QObject::connect(impl_->zoomInAction_, &QAction::triggered, this,
                   &ArtifactCompositionEditor::zoomIn);
  QObject::connect(impl_->zoomOutAction_, &QAction::triggered, this,
                   &ArtifactCompositionEditor::zoomOut);
  QObject::connect(impl_->zoomFitAction_, &QAction::triggered, this,
                   &ArtifactCompositionEditor::zoomFill);
  QObject::connect(impl_->zoom100Action_, &QAction::triggered, this,
                   &ArtifactCompositionEditor::zoom100);
  QObject::connect(impl_->editTextAction_, &QAction::triggered, this, [this]() {
    auto *selection = ArtifactLayerSelectionManager::instance();
    const auto layer =
        selection ? selection->currentLayer() : ArtifactAbstractLayerPtr{};
    if (!layer || !ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer)) {
      return;
    }
    auto *view = impl_ ? impl_->activeViewport() : nullptr;
    auto *controller = impl_ ? impl_->activeRenderController() : nullptr;
    if (view && controller && editTextLayerInline(view, layer, controller)) {
      controller->markRenderDirty();
    }
  });
  QObject::connect(impl_->compareAction_, &QAction::triggered, this, [this]() {
    openContentsViewerCompareSurfaceImpl();
  });
  QObject::connect(
      impl_->motionPathAction_, &QAction::toggled, this, [this](bool checked) {
        if (!impl_) {
          return;
        }
        if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
          settings->setCompositionShowMotionPathOverlay(checked);
        }
        if (auto *controller = impl_->renderController_) {
          controller->setShowMotionPathOverlay(checked);
        }
        impl_->forEachActiveSecondaryController(
            [checked](CompositionRenderController *controller) {
              controller->setShowMotionPathOverlay(checked);
            });
      });
  QObject::connect(
      impl_->effectHitboxAction_, &QAction::toggled, this,
      [this](bool checked) {
        if (!impl_) {
          return;
        }
        if (auto *controller = impl_->renderController_) {
          controller->setShowEffectHitboxOverlay(checked);
        }
        impl_->forEachActiveSecondaryController(
            [checked](CompositionRenderController *controller) {
              controller->setShowEffectHitboxOverlay(checked);
            });
      });
  auto *toggleMotionPathShortcut =
      new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_M), this);
  toggleMotionPathShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(toggleMotionPathShortcut, &QShortcut::activated, this,
                   [this]() {
                     if (impl_->motionPathAction_) {
                       impl_->motionPathAction_->toggle();
                     }
                   });
  auto *toggleHitboxShortcut =
      new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_H), this);
  toggleHitboxShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(toggleHitboxShortcut, &QShortcut::activated, this,
                   [this]() {
                     if (impl_->effectHitboxAction_) {
                       impl_->effectHitboxAction_->toggle();
                     }
                   });
  auto *focusSelectedLayerShortcut =
      new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F), this);
  focusSelectedLayerShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(focusSelectedLayerShortcut, &QShortcut::activated, this,
                   [this]() {
                     if (impl_) {
                       if (auto *controller = impl_->activeRenderController()) {
                         controller->focusSelectedLayer();
                       }
                     }
                   });
  auto *frameSelectedShortcut =
      new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F), this);
  frameSelectedShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(frameSelectedShortcut, &QShortcut::activated, this,
                   [this]() {
                     if (impl_) {
                       if (auto *controller = impl_->activeRenderController()) {
                         controller->focusSelectedLayer();
                       }
                     }
                   });
  auto *frameAllShortcut =
      new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_H), this);
  frameAllShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(frameAllShortcut, &QShortcut::activated, this, [this]() {
    if (impl_) {
      if (auto *controller = impl_->activeRenderController()) {
        controller->resetView();
      }
    }
  });
  auto *compareSurfaceShortcut =
      new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_V), this);
  compareSurfaceShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(compareSurfaceShortcut, &QShortcut::activated, this,
                    []() { openContentsViewerCompareSurfaceImpl(); });
  auto *compareModeAShortcut =
      new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_A), this);
  compareModeAShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(compareModeAShortcut, &QShortcut::activated, this,
                   [this]() {
                     if (impl_) {
                       if (auto *controller = impl_->activeRenderController()) {
                         controller->setCompareMode(
                           CompositionCompareMode::A);
                       }
                     }
                   });
  auto *compareModeBShortcut =
      new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_B), this);
  compareModeBShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(compareModeBShortcut, &QShortcut::activated, this,
                   [this]() {
                     if (impl_) {
                       if (auto *controller = impl_->activeRenderController()) {
                         controller->setCompareMode(
                           CompositionCompareMode::B);
                       }
                     }
                   });
  auto *compareModeOffShortcut =
      new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_O), this);
  compareModeOffShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(compareModeOffShortcut, &QShortcut::activated, this,
                   [this]() {
                     if (impl_) {
                       if (auto *controller = impl_->activeRenderController()) {
                         controller->setCompareMode(
                           CompositionCompareMode::Off);
                       }
                     }
                   });
  auto *compareReferenceShortcut =
      new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_P), this);
  compareReferenceShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(compareReferenceShortcut, &QShortcut::activated, this,
                   [this]() {
                     if (impl_) {
                       auto *controller = impl_->activeRenderController();
                       if (!controller) {
                         return;
                       }
                       const bool pinned = !controller->isReferencePinned();
                       controller->setReferencePinned(pinned);
                       if (pinned) {
                        if (auto *playback = ArtifactPlaybackService::instance()) {
                          controller->setReferenceFrame(
                              static_cast<int>(
                                  playback->currentFrame().framePosition()));
                        }
                      }
                    }
                  });
  auto *compareDiffShortcut =
      new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_D), this);
  compareDiffShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(compareDiffShortcut, &QShortcut::activated, this,
                   [this]() {
                     if (impl_) {
                       if (auto *controller = impl_->activeRenderController()) {
                         controller->setCompareMode(
                           CompositionCompareMode::Diff);
                       }
                     }
                   });
  auto *toggleViewportLayoutShortcut =
      new QShortcut(QKeySequence(Qt::Key_F9), this);
  toggleViewportLayoutShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(toggleViewportLayoutShortcut, &QShortcut::activated, this,
                   [this, setViewportLayout]() {
                     if (!impl_) {
                       return;
                     }
                     setViewportLayout(impl_->nextViewportLayoutMode());
                   });
  auto *immersiveExitShortcut =
      new QShortcut(QKeySequence(ArtifactCore::ShortcutBindings::instance()
                                     .shortcut(ArtifactCore::ShortcutId::CompositionImmersiveExit)),
                    this);
  immersiveExitShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  impl_->immersiveExitShortcut_ = immersiveExitShortcut;
  QObject::connect(
      immersiveExitShortcut, &QShortcut::activated, this, [this]() {
        if (impl_ && impl_->immersiveMode_ && impl_->immersiveAction_) {
          impl_->immersiveAction_->setChecked(false);
        }
      });

  // Resolution dropdown connection
  QObject::connect(impl_->resolutionCombo_,
                   QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                   [this](int index) {
                     auto preset = static_cast<PreviewQualityPreset>(
                         impl_->resolutionCombo_->itemData(index).toInt());
                     if (auto *svc = ArtifactProjectService::instance()) {
                       svc->setPreviewQualityPreset(preset);
                     }
                   });

  if (auto *service = ArtifactProjectService::instance()) {
    const auto syncResolutionCombo = [this](PreviewQualityPreset preset) {
      if (!impl_ || !impl_->resolutionCombo_) {
        return;
      }
      const int targetIndex =
          std::clamp(impl_->resolutionCombo_->findData(
                         QVariant::fromValue(static_cast<int>(preset))),
                     0, std::max(0, impl_->resolutionCombo_->count() - 1));
      QSignalBlocker blocker(impl_->resolutionCombo_);
      impl_->resolutionCombo_->setCurrentIndex(targetIndex);
    };
    const auto syncShadingQualityActions = [qualityFullAct, qualityHalfAct,
                                            qualityQuarterAct](
                                               PreviewQualityPreset preset) {
      const QSignalBlocker fullBlocker(qualityFullAct);
      const QSignalBlocker halfBlocker(qualityHalfAct);
      const QSignalBlocker quarterBlocker(qualityQuarterAct);
      qualityFullAct->setChecked(preset == PreviewQualityPreset::Final);
      qualityHalfAct->setChecked(preset == PreviewQualityPreset::Preview);
      qualityQuarterAct->setChecked(preset == PreviewQualityPreset::Draft);
    };
    syncResolutionCombo(service->previewQualityPreset());
    syncShadingQualityActions(service->previewQualityPreset());
    impl_->eventBusSubscriptions_.push_back(
        impl_->eventBus_.subscribe<PreviewQualityPresetChangedEvent>(
            [this, syncResolutionCombo, syncShadingQualityActions](
                const PreviewQualityPresetChangedEvent &event) {
              const auto preset =
                  static_cast<PreviewQualityPreset>(event.preset);
              syncResolutionCombo(preset);
              syncShadingQualityActions(preset);
            }));
  }

  if (auto *app = ArtifactApplicationManager::instance()) {
    impl_->eventBusSubscriptions_.push_back(
        impl_->eventBus_.subscribe<ToolChangedEvent>(
            [this](const ToolChangedEvent &event) {
              if (impl_) {
                impl_->forceFrontForPlanarEditingTool(event.toolType);
                impl_->queueToolLabelSync(this);
              }
            }));
    if (impl_) {
      impl_->queueToolLabelSync(this);
      impl_->queueSelectionSync(this);
    }
  }

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<ProjectChangedEvent>(
          [this](const ProjectChangedEvent &) {
            if (!impl_ || !impl_->renderController_) {
              return;
            }
            const auto next = resolvePreferredComposition();
            const auto current = impl_->renderController_->composition();
            if (current && next && current->id() == next->id()) {
              impl_->queueSelectionSync(this);
              return;
            }
            setComposition(next);
            impl_->queueSelectionSync(this);
          }));

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<ProjectDirtyChangedEvent>(
          [this](const ProjectDirtyChangedEvent &) {
            if (impl_) {
              impl_->queueDirtyStateSync(this);
            }
          }));

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<CurrentCompositionChangedEvent>(
          [this](const CurrentCompositionChangedEvent &event) {
            if (!impl_ || !impl_->renderController_) {
              return;
            }
            if (event.compositionId.trimmed().isEmpty()) {
              setComposition(nullptr);
              return;
            }
            auto *service = ArtifactProjectService::instance();
            if (!service) {
              setComposition(nullptr);
              return;
            }
            auto result =
                service->findComposition(CompositionID(event.compositionId));
            if (result.success) {
              const auto next = result.ptr.lock();
              const auto current = impl_->renderController_->composition();
              if (!current || !next || current->id() != next->id()) {
                setComposition(next);
              }
              return;
            }
            setComposition(nullptr);
          }));

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<SelectionChangedEvent>(
          [this](const SelectionChangedEvent &) {
            if (impl_) {
              impl_->queueSelectionSync(this);
            }
          }));

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<FrameChangedEvent>(
          [this](const FrameChangedEvent &event) {
            if (!impl_ || !impl_->renderController_) return;
            const auto comp = impl_->renderController_->composition();
            if (!comp || comp->id().toString() != event.compositionId) return;
            impl_->syncViewerFrame(event.frame);
            auto *playback = ArtifactPlaybackService::instance();
            if (playback && !playback->isPlaying()) {
              impl_->refreshTrackerFrameReview(event.frame);
            }
          }));

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<PlaybackStateChangedEvent>(
          [this](const PlaybackStateChangedEvent &) {
            if (!impl_) return;
            const auto *playback = ArtifactPlaybackService::instance();
            impl_->syncViewerFrame(
                playback ? playback->currentFrame().framePosition() : 0);
            impl_->syncPlaybackButtonState();
            impl_->refreshTrackerPanel();
          }));

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<LayerSelectionChangedEvent>(
          [this](const LayerSelectionChangedEvent &) {
            if (impl_) {
              impl_->queueSelectionSync(this);
              if (impl_->lockViewToSelection_) {
                if (auto *controller = impl_->activeRenderController()) {
                  controller->focusSelectedLayer();
                }
              }
            }
          }));

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<PlaybackCompositionChangedEvent>(
          [this](const PlaybackCompositionChangedEvent &event) {
            if (event.compositionId.trimmed().isEmpty()) {
              if (impl_ && impl_->renderController_ &&
                  !impl_->renderController_->composition()) {
                return;
              }
              setComposition(nullptr);
              return;
            }
            if (auto *service = ArtifactProjectService::instance()) {
              auto result =
                  service->findComposition(CompositionID(event.compositionId));
              if (result.success) {
                setComposition(result.ptr.lock());
                return;
              }
            }
            setComposition(nullptr);
          }));

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<CompositionViewCommandRequestedEvent>(
          [this](const CompositionViewCommandRequestedEvent &event) {
            if (!impl_) {
              return;
            }
            switch (event.kind) {
            case CompositionViewCommandKind::Reset:
              resetView();
              break;
            case CompositionViewCommandKind::ZoomIn:
              zoomIn();
              break;
            case CompositionViewCommandKind::ZoomOut:
              zoomOut();
              break;
            case CompositionViewCommandKind::ZoomFit:
              zoomFit();
              break;
            case CompositionViewCommandKind::Zoom100:
              zoom100();
              break;
            case CompositionViewCommandKind::SetGridVisible:
              if (impl_->renderController_) {
                impl_->renderController_->setShowGrid(event.visible);
                impl_->forEachActiveSecondaryController(
                    [visible = event.visible](CompositionRenderController *controller) {
                      controller->setShowGrid(visible);
                    });
              }
              if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
                settings->setCompositionShowGrid(event.visible);
              }
              break;
            case CompositionViewCommandKind::SetGuidesVisible:
              if (impl_->renderController_) {
                impl_->renderController_->setShowGuides(event.visible);
                impl_->forEachActiveSecondaryController(
                    [visible = event.visible](CompositionRenderController *controller) {
                      controller->setShowGuides(visible);
                    });
              }
              if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
                settings->setCompositionShowGuides(event.visible);
              }
              break;
            }
          }));

  QTimer::singleShot(0, this, [this]() {
    if (!impl_) {
      return;
    }

    // --- Profiler overlay (Ctrl+Shift+P to toggle) ---
    impl_->profilerOverlay_ = new ProfilerOverlayWidget(this);
    impl_->profilerOverlay_->hide();

    auto *profilerShortcut =
        new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P), this);
    QObject::connect(profilerShortcut, &QShortcut::activated, this, [this]() {
      if (!impl_ || !impl_->profilerOverlay_)
        return;
      const bool willShow = !impl_->profilerOverlay_->isVisible();
      ArtifactCore::Profiler::instance().setEnabled(willShow);
      impl_->profilerOverlay_->setVisible(willShow);
      if (willShow) {
        impl_->syncOverlayGeometry(this);
      }
    });

    // Ctrl+Shift+C: copy diagnostic report to clipboard
    auto *profilerCopyShortcut =
        new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C), this);
    QObject::connect(profilerCopyShortcut, &QShortcut::activated, this,
                     [this]() {
                       if (!ArtifactCore::Profiler::instance().isEnabled())
                         return;
                       const auto report =
                           ArtifactCore::Profiler::instance()
                               .generateDiagnosticReport(60);
                       QGuiApplication::clipboard()->setText(
                           QString::fromStdString(
                               ArtifactCore::toStdString(report)));
                     });

    // --- Profiler panel (Ctrl+Shift+D to toggle) ---
    impl_->profilerPanel_ = new ProfilerPanelWidget(nullptr);
    impl_->profilerPanel_->hide();

    auto *profilerPanelShortcut =
        new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D), this);
    QObject::connect(
        profilerPanelShortcut, &QShortcut::activated, this, [this]() {
          if (!impl_ || !impl_->profilerPanel_)
            return;
          const bool willShow = !impl_->profilerPanel_->isVisible();
          ArtifactCore::Profiler::instance().setEnabled(
              willShow || impl_->profilerOverlay_->isVisible());
          impl_->profilerPanel_->setVisible(willShow);
          if (willShow) {
            // Position panel to the right of the composite editor
            const QRect geom = frameGeometry();
            impl_->profilerPanel_->move(geom.right() + 8, geom.top());
            impl_->profilerPanel_->raise();
          }
        });

    // --- EventBus Debugger (Ctrl+Shift+E to toggle) ---
    impl_->eventBusDebugger_ = new EventBusDebuggerWidget(nullptr);
    impl_->eventBusDebugger_->hide();

    auto *eventBusDebuggerShortcut =
        new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E), this);
    QObject::connect(
        eventBusDebuggerShortcut, &QShortcut::activated, this, [this]() {
          if (!impl_ || !impl_->eventBusDebugger_)
            return;
          const bool willShow = !impl_->eventBusDebugger_->isVisible();
          impl_->eventBusDebugger_->setVisible(willShow);
          if (willShow) {
            const QRect geom = frameGeometry();
            impl_->eventBusDebugger_->move(geom.right() + 8, geom.top() + 60);
            impl_->eventBusDebugger_->raise();
          }
        });

    auto *placeWorkCursorShortcut =
        new QShortcut(QKeySequence(ArtifactCore::ShortcutBindings::instance()
                                       .shortcut(ArtifactCore::ShortcutId::WorkCursorPlace)),
                      this);
    placeWorkCursorShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    impl_->placeWorkCursorShortcut_ = placeWorkCursorShortcut;
    QObject::connect(placeWorkCursorShortcut, &QShortcut::activated, this,
                     [this]() {
                       if (!impl_ || !impl_->activeRenderController())
                         return;
                       auto *controller = impl_->activeRenderController();
                       const auto view = impl_->activeViewport();
                       if (!view) {
                         return;
                       }
                       controller->placeWorkCursorAtViewportPos(
                           ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
                               QPointF(view->width() * 0.5,
                                       view->height() * 0.5)));
                       controller->setWorkCursorLabel(
                           QStringLiteral("Placed in %1")
                               .arg(impl_->activePaneViewLabel()));
                       controller->setInfoOverlayText(
                           QStringLiteral("Work Cursor"),
                           QStringLiteral("Placed at the active viewport center"));
                     });

    auto *centerWorkCursorShortcut =
        new QShortcut(QKeySequence(ArtifactCore::ShortcutBindings::instance()
                                       .shortcut(ArtifactCore::ShortcutId::WorkCursorCenter)),
                      this);
    centerWorkCursorShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    impl_->centerWorkCursorShortcut_ = centerWorkCursorShortcut;
    QObject::connect(centerWorkCursorShortcut, &QShortcut::activated, this,
                     [this]() {
                       if (!impl_ || !impl_->activeRenderController())
                         return;
                       if (auto *controller = impl_->activeRenderController()) {
                         const auto comp = controller->composition();
                         if (!comp) {
                           return;
                         }
                         const QSize size = comp->settings().compositionSize();
                         controller->setWorkCursorCanvasPosition(
                             ArtifactCore::Coordinates::CompositionPoint2{
                                 static_cast<float>(size.width() * 0.5),
                                 static_cast<float>(size.height() * 0.5)});
                         controller->setWorkCursorLabel(
                             QStringLiteral("Centered in %1")
                                 .arg(impl_->activePaneViewLabel()));
                         controller->setInfoOverlayText(
                             QStringLiteral("Work Cursor"),
                             QStringLiteral("Centered in the composition"));
                       }
                     });

    auto *clearWorkCursorShortcut =
        new QShortcut(QKeySequence(ArtifactCore::ShortcutBindings::instance()
                                       .shortcut(ArtifactCore::ShortcutId::WorkCursorClear)),
                      this);
    clearWorkCursorShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    impl_->clearWorkCursorShortcut_ = clearWorkCursorShortcut;
    QObject::connect(clearWorkCursorShortcut, &QShortcut::activated, this,
                     [this]() {
                       if (!impl_ || !impl_->activeRenderController())
                         return;
                       auto *controller = impl_->activeRenderController();
                       controller->clearWorkCursor();
                       controller->clearInfoOverlayText();
                     });

    auto *viewUndoShortcut =
        new QShortcut(QKeySequence(ArtifactCore::ShortcutBindings::instance()
                                       .shortcut(ArtifactCore::ShortcutId::ViewUndo)),
                      this);
    viewUndoShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    impl_->viewUndoShortcut_ = viewUndoShortcut;
    QObject::connect(viewUndoShortcut, &QShortcut::activated, this, [this]() {
      if (auto *controller = impl_ ? impl_->activeRenderController() : nullptr) {
        controller->undoView();
        impl_->syncViewCubeOrientation();
        controller->setInfoOverlayText(QStringLiteral("View Undo"),
                                       impl_->activePaneViewLabel());
      }
    });

    auto *viewRedoShortcut =
        new QShortcut(QKeySequence(ArtifactCore::ShortcutBindings::instance()
                                       .shortcut(ArtifactCore::ShortcutId::ViewRedo)),
                      this);
    viewRedoShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    impl_->viewRedoShortcut_ = viewRedoShortcut;
    QObject::connect(viewRedoShortcut, &QShortcut::activated, this, [this]() {
      if (auto *controller = impl_ ? impl_->activeRenderController() : nullptr) {
        controller->redoView();
        impl_->syncViewCubeOrientation();
        controller->setInfoOverlayText(QStringLiteral("View Redo"),
                                       impl_->activePaneViewLabel());
      }
    });
  });

  updateShortcuts();
  QPointer<ArtifactCompositionEditor> guard(this);
  impl_->shortcutListenerToken_ =
      ArtifactCore::ShortcutBindings::instance().addChangeListener(
          [this, guard](ArtifactCore::ShortcutId) {
            if (!guard || !impl_) {
              return;
            }
            updateShortcuts();
          });

  qInfo() << "[CompositionEditor][Ctor] total ms=" << ctorTimer.elapsed();
}

void ArtifactCompositionEditor::updateShortcuts() {
  if (!impl_) {
    return;
  }
  auto& bindings = ArtifactCore::ShortcutBindings::instance();
  auto apply = [&bindings](QShortcut* shortcut, ArtifactCore::ShortcutId id) {
    if (shortcut) {
      shortcut->setKey(bindings.shortcut(id));
    }
  };
  apply(impl_->immersiveExitShortcut_, ArtifactCore::ShortcutId::CompositionImmersiveExit);
  apply(impl_->placeWorkCursorShortcut_, ArtifactCore::ShortcutId::WorkCursorPlace);
  apply(impl_->centerWorkCursorShortcut_, ArtifactCore::ShortcutId::WorkCursorCenter);
  apply(impl_->clearWorkCursorShortcut_, ArtifactCore::ShortcutId::WorkCursorClear);
  apply(impl_->viewUndoShortcut_, ArtifactCore::ShortcutId::ViewUndo);
  apply(impl_->viewRedoShortcut_, ArtifactCore::ShortcutId::ViewRedo);
  if (impl_->editTextAction_) {
    impl_->editTextAction_->setShortcut(bindings.shortcut(ArtifactCore::ShortcutId::LayerRename));
  }
}

void ArtifactCompositionEditor::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  if (impl_) {
    impl_->syncOverlayGeometry(this);
  }

  // Debug: event filter to trace mouse events
  installEventFilter(this);
}

ArtifactCompositionEditor::~ArtifactCompositionEditor() {
  if (impl_ && impl_->shortcutListenerToken_ != 0) {
    ArtifactCore::ShortcutBindings::instance().removeChangeListener(
        impl_->shortcutListenerToken_);
    impl_->shortcutListenerToken_ = 0;
  }
  // QToolBar::addWidget() creates QWidgetAction wrappers.  Tear those wrappers
  // down while Impl and every toolbar-owned widget are still valid instead of
  // leaving their release order to QWidget's generic child cleanup.
  if (impl_) {
    delete impl_->toolHud_;
    impl_->toolHud_ = nullptr;
    delete impl_->zoomHud_;
    impl_->zoomHud_ = nullptr;
    delete impl_->topToolbar_;
    impl_->topToolbar_ = nullptr;
  }
  delete impl_;
  impl_ = nullptr;
}

bool ArtifactCompositionEditor::event(QEvent *event) {
  if (event && impl_ && event->type() == QEvent::Show) {
    // The first QMainWindow/QADS layout pass can complete after child show
    // events. Re-check on the next turn with the final center-pane geometry.
    QTimer::singleShot(0, this, [this]() {
      if (!impl_) {
        return;
      }
      impl_->forEachActiveViewport([](CompositionViewport *view, int) {
        if (view) {
          view->scheduleViewportReadinessCheck(
              QStringLiteral("editor-show-layout"), 0);
        }
      });
      impl_->syncOverlayGeometry(this);
    });
  }
  if (event && impl_ &&
      (event->type() == QEvent::Show || event->type() == QEvent::FocusIn ||
       event->type() == QEvent::WindowActivate)) {
    if (auto *app = Artifact::ApplicationService::instance()) {
      if (auto *toolService = app->toolService()) {
        const DisplayMode serviceMode = toolService->displayMode();
        if (serviceMode != impl_->lastToolServiceDisplayMode_) {
          impl_->lastToolServiceDisplayMode_ = serviceMode;
          if (serviceMode == DisplayMode::Color ||
              serviceMode == DisplayMode::Alpha) {
            impl_->setViewportChannelDisplayMode(
                this, serviceMode == DisplayMode::Alpha
                          ? ViewportChannelDisplayMode::Alpha
                          : ViewportChannelDisplayMode::Color);
          }
        }
      }
    }
  }
  // internal event を正規経路にして、Qt signal/slot 直結へ戻しにくくする。
  if (event && impl_ &&
      event->type() == CompositionEditorDeferredEvent::eventType()) {
    auto *deferred = static_cast<CompositionEditorDeferredEvent *>(event);
    switch (deferred->kind) {
    case CompositionEditorDeferredEvent::Kind::SelectionSync:
      impl_->selectionSyncQueued_ = false;
      impl_->syncSelectionState(this);
      impl_->syncChromeSummary(this);
      return true;
    case CompositionEditorDeferredEvent::Kind::ToolLabelSync:
      impl_->toolLabelSyncQueued_ = false;
      impl_->syncToolLabel(this);
      impl_->syncChromeSummary(this);
      return true;
    case CompositionEditorDeferredEvent::Kind::DirtyStateSync:
      impl_->dirtyStateSyncQueued_ = false;
      impl_->syncChromeSummary(this);
      return true;
    }
  }
  return QWidget::event(event);
}

QSize ArtifactCompositionEditor::sizeHint() const { return QSize(1024, 720); }

void ArtifactCompositionEditor::setComposition(
    ArtifactCompositionPtr composition) {
  const auto previousComposition =
      impl_->renderController_ ? impl_->renderController_->composition()
                               : ArtifactCompositionPtr{};
  const bool sameCompositionPointer = previousComposition == composition;
  const bool sameCompositionId =
      previousComposition && composition &&
      previousComposition->id() == composition->id();

  if (impl_->renderController_) {
    impl_->renderController_->setComposition(composition);
    if (composition) {
      impl_->renderController_->start();
    }
  }
  impl_->forEachSecondaryController(
      [&composition](CompositionRenderController *controller) {
        controller->setComposition(composition);
        controller->stop();
      });
  if (composition) {
    impl_->forEachActiveSecondaryController(
        [](CompositionRenderController *controller) { controller->start(); });
  }
  if (auto *playback = ArtifactPlaybackService::instance()) {
    playback->setCurrentComposition(composition);
  }
  ArtifactAudioScrubController::instance().setComposition(composition);
  if (impl_->compositionView_ && !sameCompositionPointer && !sameCompositionId) {
    impl_->forEachActiveViewport([](CompositionViewport *view, int) {
      view->requestInitialFit();
    });
  }
  if (impl_) {
    impl_->queueSelectionSync(this);
    impl_->syncChromeSummary(this);
    impl_->refreshTrackerPanel();
    impl_->syncOverlayGeometry(this);
  }
}

void ArtifactCompositionEditor::setClearColor(const FloatColor &color) {
  if (impl_->renderController_) {
    impl_->renderController_->setClearColor(color);
  }
  impl_->forEachSecondaryController(
      [&color](CompositionRenderController *controller) {
        controller->setClearColor(color);
      });
}

void ArtifactCompositionEditor::refreshEnabledState() {
  if (!impl_) {
    return;
  }

  const auto composition = impl_->renderController_
                                ? impl_->renderController_->composition()
                                : ArtifactCompositionPtr();
  const bool hasComposition = static_cast<bool>(composition);
  const bool hasLayers = hasComposition && composition->layerCount() > 0;
  const bool enabled = hasComposition && hasLayers;

  if (impl_->layerChromeAction_) {
    impl_->layerChromeAction_->setText(impl_->layerChromeButtonLabel());
    impl_->layerChromeAction_->setChecked(impl_->layerChromeVisible_);
    impl_->layerChromeAction_->setEnabled(enabled);
  }
  if (impl_->lockViewAction_) {
    impl_->lockViewAction_->setText(impl_->lockViewButtonLabel());
    impl_->lockViewAction_->setChecked(impl_->lockViewToSelection_);
    impl_->lockViewAction_->setEnabled(enabled);
  }
  impl_->refreshTrackerPanel();
}

CompositionRenderController* ArtifactCompositionEditor::renderController() const {
  return impl_ ? impl_->renderController_ : nullptr;
}

void ArtifactCompositionEditor::activateTextEditOverlay() {
  if (!impl_ || !impl_->textEditOverlay_ || !impl_->renderController_ ||
      !impl_->renderController_->isTextEditSessionActive()) {
    return;
  }
  impl_->textEditOverlay_->setGeometry(rect());
  impl_->textEditOverlay_->setPlainText(
      impl_->renderController_->textEditSessionText());
  impl_->textEditOverlay_->show();
  impl_->textEditOverlay_->raise();
  impl_->textEditOverlay_->setFocus(Qt::OtherFocusReason);
  impl_->textEditOverlay_->placeCaretAt(
      impl_->textEditOverlay_->toPlainText().length(), false);
}

void ArtifactCompositionEditor::setPresentationMode(bool enabled) {
  if (!impl_ || impl_->presentationMode_ == enabled) {
    return;
  }
  impl_->presentationMode_ = enabled;
  impl_->syncOverlayGeometry(this);
}

QWidget* ArtifactCompositionEditor::viewportHostWidget() const {
  return impl_ ? impl_->viewportHost_ : nullptr;
}

QWidget* ArtifactCompositionEditor::trackerPanelWidget() const {
  if (!impl_) return nullptr;
  impl_->refreshTrackerPanel();
  return impl_->trackerPanel_;
}

void ArtifactCompositionEditor::play() {
  if (auto *playback = ArtifactPlaybackService::instance()) {
    playback->play();
  }
  if (impl_->renderController_) {
    impl_->renderController_->start();
  }
  impl_->forEachActiveSecondaryController(
      [](CompositionRenderController *controller) { controller->start(); });
}

void ArtifactCompositionEditor::pause() {
  if (auto *playback = ArtifactPlaybackService::instance()) {
    playback->pause();
  }
}

void ArtifactCompositionEditor::togglePlayPause() {
  if (auto *playback = ArtifactPlaybackService::instance()) {
    if (playback->isPlaying()) {
      pause();
    } else {
      play();
    }
  }
}

void ArtifactCompositionEditor::stop() {
  if (auto *playback = ArtifactPlaybackService::instance()) {
    playback->stop();
  }
  if (impl_->renderController_) {
    impl_->renderController_->stop();
  }
  impl_->forEachSecondaryController(
      [](CompositionRenderController *controller) { controller->stop(); });
}

void ArtifactCompositionEditor::seekToFrame(qint64 frame) {
  if (auto *playback = ArtifactPlaybackService::instance()) {
    playback->goToFrame(FramePosition(frame));
  }
}

void ArtifactCompositionEditor::resetView() {
  if (auto *controller = impl_ ? impl_->activeRenderController() : nullptr) {
    controller->resetView();
    impl_->refreshViewportStateLabels();
  }
}

void ArtifactCompositionEditor::zoomIn() {
  auto *controller = impl_ ? impl_->activeRenderController() : nullptr;
  auto *view = impl_ ? impl_->activeViewport() : nullptr;
  if (controller && view) {
    controller->zoomInAt(
        ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
            QPointF(view->width() * 0.5, view->height() * 0.5)));
    impl_->refreshViewportStateLabels();
  }
}

void ArtifactCompositionEditor::zoomOut() {
  auto *controller = impl_ ? impl_->activeRenderController() : nullptr;
  auto *view = impl_ ? impl_->activeViewport() : nullptr;
  if (controller && view) {
    controller->zoomOutAt(
        ArtifactCore::Coordinates::screenLogicalPointFromQPointF(
            QPointF(view->width() * 0.5, view->height() * 0.5)));
    impl_->refreshViewportStateLabels();
  }
}

void ArtifactCompositionEditor::zoomFit() {
  if (auto *controller = impl_ ? impl_->activeRenderController() : nullptr) {
    controller->zoomFit();
    impl_->refreshViewportStateLabels();
  }
}

void ArtifactCompositionEditor::zoomFill() {
  if (auto *controller = impl_ ? impl_->activeRenderController() : nullptr) {
    controller->zoomFill();
    impl_->refreshViewportStateLabels();
  }
}

void ArtifactCompositionEditor::zoom100() {
  if (auto *controller = impl_ ? impl_->activeRenderController() : nullptr) {
    controller->zoom100();
    impl_->refreshViewportStateLabels();
  }
}

void ArtifactCompositionEditor::syncViewCubeOrientation() {
  if (impl_) {
    impl_->syncViewCubeOrientation();
  }
}

bool ArtifactCompositionEditor::handleImportPlacementKeyPress(QKeyEvent *event) {
  return impl_ ? impl_->handleImportPlacementKeyPress(this, event) : false;
}

void ArtifactCompositionEditor::toggleViewportToolboxes() {
  if (impl_) {
    impl_->toggleViewportToolboxes(this);
  }
}

} // namespace Artifact

extern "C++" QWidget* Artifact::beginCompositionFocusReview(
    QWidget* widget, CompositionFocusReviewState& state)
{
  auto* editor = qobject_cast<ArtifactCompositionEditor*>(widget);
  if (!editor) return nullptr;
  editor->setPresentationMode(true);
  if (auto* controller = editor->renderController()) {
    state = {controller->isShowGuides(), controller->isShowSafeMargins(),
             controller->isShowGizmoOverlay(), controller->isShowGrid()};
    controller->setShowGuides(false);
    controller->setShowSafeMargins(false);
    controller->setShowGizmoOverlay(false);
    controller->setShowGrid(false);
  }
  return editor;
}

extern "C++" void Artifact::endCompositionFocusReview(
    QWidget* widget, const CompositionFocusReviewState& state)
{
  auto* editor = static_cast<ArtifactCompositionEditor*>(widget);
  editor->setPresentationMode(false);
  if (auto* controller = editor->renderController()) {
    controller->setShowGuides(state.showGuides);
    controller->setShowSafeMargins(state.showSafeMargins);
    controller->setShowGizmoOverlay(state.showGizmo);
    controller->setShowGrid(state.showGrid);
  }
}

extern "C++" void Artifact::toggleCompositionFocusReviewPlayback(QWidget* widget)
{
  static_cast<ArtifactCompositionEditor*>(widget)->togglePlayPause();
}

extern "C++" void Artifact::pauseCompositionFocusReviewPlayback(QWidget* widget)
{
  static_cast<ArtifactCompositionEditor*>(widget)->pause();
}
