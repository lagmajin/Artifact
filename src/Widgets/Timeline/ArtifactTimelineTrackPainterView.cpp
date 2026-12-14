module;
#include <random>
#include <functional>
#include <iterator>
#include <QContextMenuEvent>
#include <QAction>
#include <QApplication>
#include <QCursor>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDesktopServices>
#include <QFont>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFocusEvent>
#include <QHash>
#include <QImage>
#include <QIcon>
#include <QKeyEvent>
#include <QInputDialog>
#include <QLineF>
#include <QLineEdit>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QMimeData>
#include <QMessageBox>
#include <cmath>
#include <limits>
#include <optional>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QMenu>
#include <QToolButton>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>
#include <QPair>
#include <QRect>
#include <QRectF>
#include <QSizeF>
#include <QPointer>
#include <QPoint>
#include <QBrush>
#include <QSet>
#include <QSize>
#include <QStringList>
#include <QToolTip>
#include <QUrl>
#include <QtGlobal>
#include <wobjectimpl.h>
#include "TimelinePlayheadDraw.hpp"


module Artifact.Timeline.TrackPainterView;
import Memory.SharedPtr;

import Application.AppSettings;
import Settings.Accessibility;
import Clipboard.ClipboardManager;
import ArtifactCore.Utils.PerformanceProfiler;
import Widgets.Utils.CSS;
import Artifact.Widgets.Timeline;
import Artifact.Application.Manager;
import Artifact.Service.Application;
import Artifact.Tool.Service;
import Artifact.Tool.Manager;
import Artifact.Composition.Abstract;
import Artifact.Layer.Abstract;
import Artifact.Layer.Abstract.Utilities;
import Layer.Blend;
import Artifact.Layer.Audio;
import Artifact.Layer.Image;
import Artifact.Layer.Text;
import Artifact.Layer.InitParams;
import Artifact.Color.OCIOManager;
import Artifact.Layer.Video;
import Artifact.Layers.Selection.Manager;
import Artifact.Widgets.LayerPanelWidget;
import Artifact.Audio.Waveform;
import Artifact.Timeline.KeyframeModel;
import Artifact.Timeline.KeyBinding;
import Artifact.Service.Project;
import Artifact.Service.Playback;
import Artifact.Composition.InOutPoints;
import Artifact.Service.ActiveContext;
import Event.Bus;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Timeline.View.Types;
import Artifact.Event.Timeline.Selection.Types;
import Artifact.Event.Timeline.Edit.Types;
import Artifact.Event.Timeline.Playback.Types;
import Math.Interpolate;
import Translation.Manager;
import File.TypeDetector;
import Frame.Position;
import Frame.Range;
import Property.Abstract;
import Undo.UndoManager;
import Artifact.Timeline.KeyframeUndoCommand;
import Artifact.Timeline.KeyframeApplyCommands;
import Time.Rational;
import UI.ShortcutBindings;
import Input.Operator;
import Utils.Path;

namespace Artifact {

void restorePropertyKeyframes(
    const ArtifactCore::AbstractPropertyPtr &property,
    const std::vector<ArtifactCore::KeyFrame> &keyframes);

static QPoint accessibilityMenuPosition(const QMenu &menu,
                                        const QPoint &origin) {
  int x = origin.x();
  int y = origin.y();
  Accessibility::adjustContextMenuPosition(x, y, menu.sizeHint().width());
  return QPoint(x, y);
}

// AE Easy Ease (F9) 互換: 選択キーフレームの前後キーフレームから velocity に基づき
// ベジェ制御点を自動算出する。スカラー値のみ対応し、非スカラー値（カラー等）や
// 隣接キーフレームがない場合は AE 標準の固定ハンドルへフォールバックする。
bool tryComputeEasyEaseHandles(const std::vector<ArtifactCore::KeyFrame>& keyframes,
                               const ArtifactCore::KeyFrame& cur,
                               const bool easeIn,
                               const bool easeOut,
                               float& outCp1x, float& outCp1y,
                               float& outCp2x, float& outCp2y)
{
    const auto toScalar = [](const QVariant& v, bool& ok) -> double {
        ok = v.canConvert<double>() && v.userType() != QMetaType::QColor
             && v.userType() != QMetaType::QVector2D
             && v.userType() != QMetaType::QVector3D
             && v.userType() != QMetaType::QVector4D;
        return ok ? v.toDouble() : 0.0;
    };

    bool curOk = false;
    const double curVal = toScalar(cur.value, curOk);
    if (!curOk) {
        return false;
    }

    const ArtifactCore::KeyFrame* prev = nullptr;
    const ArtifactCore::KeyFrame* next = nullptr;
    for (const auto& kf : keyframes) {
        if (kf.time < cur.time) {
            prev = &kf;
        } else if (kf.time > cur.time) {
            next = &kf;
            break;
        }
    }
    if (!prev || !next) {
        return false;
    }

    bool prevOk = false;
    bool nextOk = false;
    const double prevVal = toScalar(prev->value, prevOk);
    const double nextVal = toScalar(next->value, nextOk);
    if (!prevOk || !nextOk) {
        return false;
    }

    const double d1 = (cur.time - prev->time).toDouble();
    const double d2 = (next->time - cur.time).toDouble();
    if (d1 <= 0.0 || d2 <= 0.0) {
        return false;
    }
    const double v1 = (curVal - prevVal) / d1;
    const double v2 = (nextVal - curVal) / d2;

    const double valueSpan = nextVal - prevVal;
    const double vEps = 1e-6;
    if (std::fabs(valueSpan) <= vEps) {
        return false;
    }

    // Keep control-point coordinates in the normalized segment space. The
    // neighboring value deltas provide the local velocity estimate.
    float inX = 1.0f / 3.0f;
    // Convert neighboring velocities into the current segment's normalized
    // value/time space. This keeps unevenly spaced keyframes velocity-aware.
    float inY = static_cast<float>(v1 * d2 / (3.0 * valueSpan));
    float outX = 2.0f / 3.0f;
    float outY = static_cast<float>(1.0 - v2 * d2 / (3.0 * valueSpan));
    inY = std::clamp(inY, -2.0f, 2.0f);
    outY = std::clamp(outY, -2.0f, 2.0f);

    // EaseIn/EaseOut select which side of the current keyframe is affected;
    // neither side should discard the velocity-derived tangent.
    if (easeIn) inX = std::min(inX, 0.33f);
    if (easeOut) outX = std::max(outX, 0.67f);

    outCp1x = inX;
    outCp1y = inY;
    outCp2x = outX;
    outCp2y = outY;
    return true;
}

W_OBJECT_IMPL(ArtifactTimelineTrackPainterView)

namespace {
QString tt(const char* key, const char* fallback)
{
  return Artifact::TranslationManager::instance().tr(QString::fromUtf8(key), QString::fromUtf8(fallback));
}

double safeTimelineFrameRate(const ArtifactCompositionPtr &composition)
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

double safeTimelineFrameRate(const ArtifactAbstractComposition *composition)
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

int timelineFrameRateScale(const ArtifactCompositionPtr &composition)
{
  return static_cast<int>(std::llround(safeTimelineFrameRate(composition)));
}

int timelineFrameRateScale(const ArtifactAbstractComposition *composition)
{
  return static_cast<int>(std::llround(safeTimelineFrameRate(composition)));
}

QMessageBox::StandardButton centeredQuestion(QWidget* parent,
                                             const QString& title,
                                             const QString& text)
{
  QMessageBox box(parent ? parent->window() : nullptr);
  box.setWindowTitle(title);
  box.setIcon(QMessageBox::Question);
  box.setText(text);
  box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
  box.setDefaultButton(QMessageBox::No);
  box.adjustSize();
  if (QWidget* owner = parent ? parent->window() : nullptr) {
    const QRect ownerRect = owner->frameGeometry();
    const QSize dialogSize = box.sizeHint();
    box.move(ownerRect.center() -
             QPoint(dialogSize.width() / 2, dialogSize.height() / 2));
  }
  return static_cast<QMessageBox::StandardButton>(box.exec());
}

ArtifactCore::AbstractPropertyPtr findLayerPropertyByPath(
    const ArtifactAbstractLayerPtr &layer, const QString &propertyPath);

struct TimelineThemeColors {
  QColor background;
  QColor surface;
  QColor border;
  QColor accent;
  QColor text;
};

TimelineThemeColors timelineThemeColors() {
  const auto &theme = ArtifactCore::currentDCCTheme();
  return {
      QColor(35, 39, 43), QColor(38, 42, 46),
      QColor(theme.borderColor),     QColor(theme.accentColor),
      QColor(theme.textColor),
  };
}

constexpr int kDefaultTrackHeight = 36;
constexpr int kTrackSpacing = 0;
constexpr int kClipPadding = 6;
constexpr int kMinTrackCount = 1;
constexpr double kMarkerLaneStep = 8.0;
constexpr double kKeyframeSnapToPlayheadThresholdFrames = 0.35;

QIcon timelineStudioIcon(const QString &name) {
  return QIcon(ArtifactCore::resolveIconPath(QStringLiteral("Studio/%1.svg").arg(name)));
}

void drawClipBar(QPainter& painter, const QRectF& rect,
                 const ArtifactTimelineTrackPainterView::ClipBarStyle style,
                 const QColor& fill, const QPen& pen,
                 const bool fillClip = true) {
  painter.setPen(pen);
  painter.setBrush(fillClip ? QBrush(fill) : QBrush(Qt::NoBrush));
  if (style == ArtifactTimelineTrackPainterView::ClipBarStyle::Notched &&
      rect.width() >= 16.0 && rect.height() >= 8.0) {
    const qreal notch = std::min({4.0, rect.height() * 0.26,
                                  rect.width() * 0.12});
    const qreal middleY = rect.center().y();
    const QPointF points[] = {
        QPointF(rect.left() + notch, rect.top()),
        QPointF(rect.right() - notch, rect.top()),
        QPointF(rect.right(), rect.top() + notch),
        QPointF(rect.right() - notch, middleY),
        QPointF(rect.right(), rect.bottom() - notch),
        QPointF(rect.right() - notch, rect.bottom()),
        QPointF(rect.left() + notch, rect.bottom()),
        QPointF(rect.left(), rect.bottom() - notch),
        QPointF(rect.left() + notch, middleY),
        QPointF(rect.left(), rect.top() + notch),
    };
    painter.drawPolygon(points, 10);
  } else {
    const qreal radius =
        style == ArtifactTimelineTrackPainterView::ClipBarStyle::SoftBevel
            ? 2.0
            : 0.0;
    painter.drawRoundedRect(rect, radius, radius);
  }

  if (fillClip &&
      style == ArtifactTimelineTrackPainterView::ClipBarStyle::SoftBevel &&
      rect.height() >= 8.0) {
    QColor topHighlight = fill.lighter(122);
    topHighlight.setAlpha(76);
    painter.setPen(Qt::NoPen);
    painter.setBrush(topHighlight);
    painter.drawRoundedRect(QRectF(rect.left() + 1.0, rect.top() + 1.0,
                                   std::max(0.0, rect.width() - 2.0), 1.5),
                            0.75, 0.75);
  }
}

void setActionIcon(QAction *action, const QString &name) {
  if (action) {
    action->setIcon(timelineStudioIcon(name));
  }
}

void setMenuIcon(QMenu *menu, const QString &name) {
  if (menu) {
    menu->setIcon(timelineStudioIcon(name));
  }
}

bool moveTimelineLayer(const CompositionID &compositionId,
                       const QString &layerIdText,
                       const qint64 startFrame,
                       const qint64 durationFrame) {
  auto *svc = ArtifactProjectService::instance();
  if (!svc || layerIdText.trimmed().isEmpty()) {
    return false;
  }
  auto result = svc->findComposition(compositionId);
  if (!result.success) {
    return false;
  }
  const auto composition = result.ptr.lock();
  if (!composition) {
    return false;
  }
  const auto layer = composition->layerById(LayerID(layerIdText));
  if (!layer) {
    return false;
  }
  layer->setInPoint(FramePosition(startFrame));
  layer->setOutPoint(FramePosition(std::max<qint64>(startFrame + 1, startFrame + durationFrame)));
  layer->setStartTime(FramePosition(startFrame));
  layer->changed();
  return true;
}

LayerType inferDroppedLayerType(const QString &filePath) {
  if (filePath.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive)) {
    return LayerType::Shape;
  }
  ArtifactCore::FileTypeDetector detector;
  switch (detector.detectByExtension(filePath)) {
  case ArtifactCore::FileType::Image:
    return LayerType::Image;
  case ArtifactCore::FileType::Video:
    return LayerType::Video;
  case ArtifactCore::FileType::Audio:
    return LayerType::Audio;
  default:
    return LayerType::Unknown;
  }
}

bool isAcceptedDroppedLayerType(const LayerType type) {
  return type == LayerType::Image || type == LayerType::Video ||
         type == LayerType::Audio || type == LayerType::Shape;
}

bool hasAcceptedDroppedAssetUrl(const QMimeData *mime) {
  if (!mime || !mime->hasUrls()) {
    return false;
  }
  // dragMoveEvent can fire many times per second. Keep hover validation free
  // of filesystem probes; the drop path performs the authoritative exists /
  // directory checks once before importing.
  for (const auto &url : mime->urls()) {
    if (url.isLocalFile() &&
        isAcceptedDroppedLayerType(inferDroppedLayerType(url.toLocalFile()))) {
      return true;
    }
  }
  return false;
}

QStringList collectDroppedAssetPaths(const QMimeData *mime) {
  QStringList paths;
  if (!mime) {
    return paths;
  }

  if (mime->hasUrls()) {
    for (const auto &url : mime->urls()) {
      if (!url.isLocalFile()) {
        continue;
      }
      const QString filePath = url.toLocalFile();
      const QFileInfo info(filePath);
      if (!info.exists() || info.isDir()) {
        continue;
      }
      if (isAcceptedDroppedLayerType(inferDroppedLayerType(filePath))) {
        paths.append(filePath);
      }
    }
  }

  if (!paths.isEmpty() || !mime->hasText()) {
    return paths;
  }

  const QStringList lines =
      mime->text().split(QStringLiteral("\n"), Qt::SkipEmptyParts);
  for (const QString &line : lines) {
    const QString filePath = line.trimmed();
    if (filePath.isEmpty()) {
      continue;
    }
    const QFileInfo info(filePath);
    if (!info.exists() || info.isDir()) {
      continue;
    }
    if (isAcceptedDroppedLayerType(inferDroppedLayerType(filePath))) {
      paths.append(filePath);
    }
  }
  return paths;
}

void enqueueDroppedTimelineAssets(const QStringList &validPaths) {
  auto *svc = ArtifactProjectService::instance();
  if (!svc || validPaths.isEmpty()) {
    return;
  }

  svc->importAssetsFromPathsAsync(validPaths, [svc](QStringList imported) {
    if (!svc || imported.isEmpty()) {
      return;
    }

    for (const auto &path : imported) {
      const LayerType type = inferDroppedLayerType(path);
      if (type == LayerType::Image) {
        ArtifactImageInitParams params(QFileInfo(path).baseName());
        params.setImagePath(path);
        svc->addLayerToCurrentComposition(params);
      } else if (type == LayerType::Shape) {
        ArtifactSvgInitParams params(QFileInfo(path).baseName());
        params.setSvgPath(path);
        svc->addLayerToCurrentComposition(params);
      } else if (type == LayerType::Audio) {
        ArtifactAudioInitParams params(QFileInfo(path).baseName());
        params.setAudioPath(path);
        svc->addLayerToCurrentComposition(params);
      } else if (type == LayerType::Video) {
        ArtifactVideoInitParams params(QFileInfo(path).baseName());
        params.setVideoPath(path);
        svc->addLayerToCurrentComposition(params);
      } else {
        ArtifactLayerInitParams params(QFileInfo(path).baseName(), type);
        svc->addLayerToCurrentComposition(params);
      }
    }
  });
}

double clampDurationFrames(const double value) {
  return std::isfinite(value) ? std::max(1.0, value) : 1.0;
}

double clampPixelsPerFrame(const double value) {
  return std::isfinite(value) ? std::clamp(value, 0.05, 64.0) : 2.0;
}

bool timelineAllowOverscroll() {
  if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
    return settings->timelineAllowOverscroll();
  }
  return false;
}

bool deleteSelectedLayersFromTimeline(QWidget *parent) {
  auto *service = ArtifactProjectService::instance();
  auto *selection = ArtifactLayerSelectionManager::instance();
  const auto selectedLayers = selection ? selection->selectedLayers()
                                        : QSet<ArtifactAbstractLayerPtr>{};
  if (!service || selectedLayers.isEmpty()) {
    return false;
  }

  auto comp = service->currentComposition().lock();
  if (!comp) {
    return false;
  }

  QVector<LayerID> layerIds;
  layerIds.reserve(selectedLayers.size());
  for (const auto &layer : selectedLayers) {
    if (layer) {
      layerIds.push_back(layer->id());
    }
  }
  if (layerIds.isEmpty()) {
    return false;
  }

  bool confirmed = false;
  if (layerIds.size() == 1) {
    const QString message =
        service->layerRemovalConfirmationMessage(comp->id(), layerIds.front());
    confirmed = centeredQuestion(parent, QStringLiteral("Delete Layer"),
                                 message) == QMessageBox::Yes;
  } else {
    confirmed =
        centeredQuestion(parent, QStringLiteral("Delete Layers"),
                         QStringLiteral("Delete %1 selected layers?")
                             .arg(layerIds.size())) == QMessageBox::Yes;
  }
  if (!confirmed) {
    return false;
  }

  if (auto *selectionManager = ArtifactLayerSelectionManager::instance()) {
    selectionManager->clearSelection();
  }

  bool removed = false;
  for (const auto &layerId : layerIds) {
    removed = service->removeLayerFromComposition(comp->id(), layerId) || removed;
  }
  return removed;
}

double timelineOverscrollPaddingPx(const QWidget *widget) {
  const double widthHint = widget ? static_cast<double>(widget->width()) : 640.0;
  return std::clamp(std::max(96.0, widthHint * 0.25), 96.0, 320.0);
}

double clampTimelineHorizontalOffset(const QWidget *widget,
                                     const double durationFrames,
                                     const double pixelsPerFrame,
                                     const double offset) {
  const double maxOffset =
      std::max(0.0, durationFrames * std::max(0.001, pixelsPerFrame) -
                        static_cast<double>(std::max(1, widget ? widget->width() : 1)));
  if (timelineAllowOverscroll()) {
    const double pad = timelineOverscrollPaddingPx(widget);
    return std::clamp(offset, -pad, maxOffset + pad);
  }
  return std::clamp(offset, 0.0, maxOffset);
}

int trackTopAt(const QVector<int> &heights, const int trackIndex) {
  int y = 0;
  for (int i = 0; i < trackIndex && i < heights.size(); ++i) {
    y += heights[i] + kTrackSpacing;
  }
  return y;
}

int trackTopAt(const QVector<int> &trackTops, const QVector<int> &heights,
               const int trackIndex) {
  if (trackIndex < 0 || trackIndex >= heights.size()) {
    return 0;
  }
  if (trackIndex < trackTops.size()) {
    return trackTops[trackIndex];
  }
  return trackTopAt(heights, trackIndex);
}

int totalTrackContentHeight(const QVector<int> &heights) {
  int h = 0;
  for (int i = 0; i < heights.size(); ++i) {
    h += heights[i];
    if (i + 1 < heights.size()) {
      h += kTrackSpacing;
    }
  }
  return h;
}

bool applyTimelineLayerRangeEdit(const ArtifactAbstractLayerPtr &layer,
                                 qint64 startFrame,
                                 qint64 durationFrame,
                                 bool preserveExistingDuration);

constexpr int kEdgeHitZone = 6;

static int edgeHitZone() {
    return Artifact::Accessibility::scaledSize(kEdgeHitZone);
}

enum class DragMode { None, MoveBody, ResizeLeft, ResizeRight, SlideBody };

struct HitResult {
  DragMode mode = DragMode::None;
  int clipIndex = -1;
};

struct MarkerHitResult {
  int markerIndex = -1;
};

enum class KeyframeAreaHitPart { None, Body, LeftEdge, RightEdge };

struct KeyframeAreaVisual {
  int startMarkerIndex = -1;
  int endMarkerIndex = -1;
  int trackIndex = -1;
  LayerID layerId;
  QString propertyPath;
  double startFrame = 0.0;
  double endFrame = 0.0;
  QVariant value;
  QVariant endValue;
  QRectF bodyRect;
  QRectF leftHandleRect;
  QRectF rightHandleRect;
};

struct KeyframeAreaHitResult {
  int areaIndex = -1;
  KeyframeAreaHitPart part = KeyframeAreaHitPart::None;
};

struct KeyframeFrameMoveRequest {
  LayerID layerId;
  QString propertyPath;
  qint64 fromFrame = -1;
  qint64 toFrame = -1;
};

bool isFlatAreaCandidate(const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &lhs,
                         const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &rhs) {
  if (lhs.layerId != rhs.layerId || lhs.propertyPath != rhs.propertyPath ||
      lhs.trackIndex != rhs.trackIndex) {
    return false;
  }
  if (static_cast<qint64>(std::llround(rhs.frame)) -
          static_cast<qint64>(std::llround(lhs.frame)) < 1) {
    return false;
  }
  if (lhs.value.isValid() && rhs.value.isValid() && lhs.value != rhs.value) {
    return false;
  }
  return true;
}

QVector<KeyframeAreaVisual> collectKeyframeAreas(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const QVector<int> &heights, const QVector<int> &trackTops,
    const double ppf, const double xOffset, const double yOffset) {
  QVector<KeyframeAreaVisual> areas;
  for (int i = 0; i + 1 < markers.size(); ++i) {
    const auto &start = markers[i];
    const auto &end = markers[i + 1];
    if (!isFlatAreaCandidate(start, end)) {
      continue;
    }
    if (start.trackIndex < 0 || start.trackIndex >= heights.size()) {
      continue;
    }
    const int trackTop = trackTopAt(trackTops, heights, start.trackIndex);
    const int trackH = heights.value(start.trackIndex, kDefaultTrackHeight);
    const double leftX = start.frame * ppf - xOffset;
    const double rightX = end.frame * ppf - xOffset;
    const double width = std::max(8.0, rightX - leftX);
    const QRectF bodyRect(leftX, trackTop + 5.0 - yOffset, width,
                          std::max(4, trackH - 10));
    const QRectF leftHandleRect(leftX - 3.0, bodyRect.top(), 8.0, bodyRect.height());
    const QRectF rightHandleRect(rightX - 5.0, bodyRect.top(), 8.0, bodyRect.height());
    areas.push_back({i, i + 1, start.trackIndex, start.layerId, start.propertyPath,
                     start.frame, end.frame, start.value, end.value, bodyRect,
                     leftHandleRect, rightHandleRect});
  }
  return areas;
}

QColor keyframeAreaTintFor(const KeyframeAreaVisual& area, const TimelineThemeColors& theme)
{
  auto numeric = [](const QVariant& v, bool* ok) -> double {
    if (v.canConvert<double>()) {
      return v.toDouble(ok);
    }
    if (ok) {
      *ok = false;
    }
    return 0.0;
  };

  bool okStart = false;
  bool okEnd = false;
  const double startValue = numeric(area.value, &okStart);
  const double endValue = numeric(area.endValue, &okEnd);
  if (!okStart || !okEnd) {
    QColor neutral = theme.accent;
    neutral.setAlpha(52);
    return neutral;
  }

  const double delta = endValue - startValue;
  if (std::abs(delta) < 1e-6) {
    QColor neutral = theme.text;
    neutral.setAlpha(50);
    return neutral;
  }

  QColor tint = delta > 0.0 ? QColor(255, 134, 95) : QColor(90, 170, 255);
  tint.setAlpha(60);
  return tint;
}

KeyframeAreaHitResult hitTestKeyframeAreas(
    const QVector<KeyframeAreaVisual> &areas, const double mouseX,
    const double mouseY) {
  for (int i = 0; i < areas.size(); ++i) {
    const auto &area = areas[i];
    const QPointF pos(mouseX, mouseY);
    if (area.leftHandleRect.contains(pos)) {
      return {i, KeyframeAreaHitPart::LeftEdge};
    }
    if (area.rightHandleRect.contains(pos)) {
      return {i, KeyframeAreaHitPart::RightEdge};
    }
    if (area.bodyRect.contains(pos)) {
      return {i, KeyframeAreaHitPart::Body};
    }
  }
  return {};
}

QString keyframeSelectionKey(const LayerID &layerId,
                             const QString &propertyPath, qint64 frame);

struct KeyframePropertyRef {
  LayerID layerId;
  QString propertyPath;
};

struct KeyframePropertySnapshot {
  LayerID layerId;
  QString propertyPath;
  std::vector<ArtifactCore::KeyFrame> keyframes;
  bool animatable = false;
};

QVector<KeyframePropertyRef> collectPropertyRefsFromMarkers(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers);
QVector<KeyframePropertySnapshot> captureKeyframePropertySnapshots(
    const ArtifactCompositionPtr &composition,
    const QVector<KeyframePropertyRef> &refs);
bool applyKeyframePropertySnapshots(
    const ArtifactCompositionPtr &composition,
    const QVector<KeyframePropertySnapshot> &snapshots);
void restorePropertyKeyframes(
    const ArtifactCore::AbstractPropertyPtr &property,
    const std::vector<ArtifactCore::KeyFrame> &keyframes) {
  if (!property) return;
  property->clearKeyFrames();
    for (const auto &keyframe : keyframes) {
    property->addKeyFrame(keyframe.time, keyframe.value, keyframe.interpolation,
                          keyframe.cp1_x, keyframe.cp1_y, keyframe.cp2_x,
                          keyframe.cp2_y, keyframe.roving);
    property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
    property->setKeyFrameColorLabelAt(keyframe.time, keyframe.colorLabel);
    property->setKeyFrameSoftAt(keyframe.time, keyframe.soft);
  }
}

QSet<QString> keyframeSelectionSetForArea(const KeyframeAreaVisual &area) {
  QSet<QString> selection;
  selection.insert(keyframeSelectionKey(
      area.layerId, area.propertyPath,
      static_cast<qint64>(std::llround(area.startFrame))));
  selection.insert(keyframeSelectionKey(
      area.layerId, area.propertyPath,
      static_cast<qint64>(std::llround(area.endFrame))));
  return selection;
}

std::optional<KeyframeAreaVisual> selectedKeyframeAreaFromMarkers(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const QSet<QString> &selectedKeys, const QVector<int> &heights,
    const QVector<int> &trackTops, const double ppf, const double xOffset,
    const double yOffset) {
  if (selectedKeys.size() != 2) {
    return std::nullopt;
  }
  const auto areas =
      collectKeyframeAreas(markers, heights, trackTops, ppf, xOffset, yOffset);
  for (const auto &area : areas) {
    if (keyframeSelectionSetForArea(area) == selectedKeys) {
      return area;
    }
  }
  return std::nullopt;
}

bool applyValueToKeyframeArea(
    const ArtifactCompositionPtr &composition, const KeyframeAreaVisual &area,
    const QVariant &value, QVector<KeyframePropertySnapshot> *outBeforeSnapshots,
    QVector<KeyframePropertySnapshot> *outAfterSnapshots) {
  if (!composition || area.layerId.isNil() || area.propertyPath.trimmed().isEmpty()) {
    return false;
  }
  const QVector<KeyframePropertyRef> refs{{area.layerId, area.propertyPath}};
  const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
  if (beforeSnapshots.isEmpty()) {
    return false;
  }
  auto afterSnapshots = beforeSnapshots;
  const int64_t scale = timelineFrameRateScale(composition);
  const RationalTime startTime(
      static_cast<qint64>(std::llround(area.startFrame)), scale);
  const RationalTime endTime(
      static_cast<qint64>(std::llround(area.endFrame)), scale);

  bool changed = false;
  for (auto &snapshot : afterSnapshots) {
    if (snapshot.layerId != area.layerId ||
        snapshot.propertyPath != area.propertyPath) {
      continue;
    }
    for (auto &keyframe : snapshot.keyframes) {
      if (keyframe.time == startTime || keyframe.time == endTime) {
        if (keyframe.value != value) {
          keyframe.value = value;
          changed = true;
        }
      }
    }
  }
  if (!changed) {
    return false;
  }

  if (!applyKeyframePropertySnapshots(composition, afterSnapshots)) {
    applyKeyframePropertySnapshots(composition, beforeSnapshots);
    return false;
  }
  if (outBeforeSnapshots) {
    *outBeforeSnapshots = beforeSnapshots;
  }
  if (outAfterSnapshots) {
    *outAfterSnapshots = afterSnapshots;
  }
  return true;
}

bool applyNumericValueToSelectedKeyframeMarkers(
    const ArtifactCompositionPtr &composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const double numericValue, QVector<KeyframePropertySnapshot> *outBeforeSnapshots,
    QVector<KeyframePropertySnapshot> *outAfterSnapshots) {
  if (!composition || markers.isEmpty()) {
    return false;
  }

  const auto refs = collectPropertyRefsFromMarkers(markers);
  const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
  if (beforeSnapshots.isEmpty()) {
    return false;
  }

  const int fpsScale = timelineFrameRateScale(composition);
  QSet<QString> selectedKeys;
  for (const auto &marker : markers) {
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    selectedKeys.insert(keyframeSelectionKey(marker.layerId, marker.propertyPath, frame));
  }

  auto afterSnapshots = beforeSnapshots;
  bool changed = false;
  for (auto &snapshot : afterSnapshots) {
    const auto layer = composition->layerById(snapshot.layerId);
    if (!layer) {
      continue;
    }
    const auto property = findLayerPropertyByPath(layer, snapshot.propertyPath);
    if (!property) {
      continue;
    }
    const auto type = property->getType();
    if (type != ArtifactCore::PropertyType::Float &&
        type != ArtifactCore::PropertyType::Integer) {
      continue;
    }

    for (auto &keyframe : snapshot.keyframes) {
      const qint64 frame = keyframe.time.rescaledTo(fpsScale);
      const QString key =
          keyframeSelectionKey(snapshot.layerId, snapshot.propertyPath, frame);
      if (!selectedKeys.contains(key)) {
        continue;
      }
      const QVariant nextValue =
          type == ArtifactCore::PropertyType::Integer
              ? QVariant(static_cast<qint64>(std::llround(numericValue)))
              : QVariant(numericValue);
      if (keyframe.value == nextValue) {
        continue;
      }
      keyframe.value = nextValue;
      changed = true;
    }
  }

  if (!changed) {
    return false;
  }

  if (!applyKeyframePropertySnapshots(composition, afterSnapshots)) {
    applyKeyframePropertySnapshots(composition, beforeSnapshots);
    return false;
  }
  if (outBeforeSnapshots) {
    *outBeforeSnapshots = beforeSnapshots;
  }
  if (outAfterSnapshots) {
    *outAfterSnapshots = afterSnapshots;
  }
  return true;
}

bool sameKeyframeLane(
    const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &lhs,
    const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &rhs) {
  return lhs.layerId == rhs.layerId && lhs.propertyPath == rhs.propertyPath &&
         lhs.trackIndex == rhs.trackIndex;
}

double keyframeAreaBodyTargetDelta(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const KeyframeAreaVisual &area, const double rawDeltaFrames,
    const double maxFrame) {
  double minDelta = -area.startFrame;
  double maxDelta = maxFrame - area.endFrame;
  if (area.startMarkerIndex > 0) {
    const auto &prev = markers[area.startMarkerIndex - 1];
    const auto &start = markers[area.startMarkerIndex];
    if (sameKeyframeLane(prev, start)) {
      minDelta = std::max(minDelta, prev.frame + 1.0 - area.startFrame);
    }
  }
  if (area.endMarkerIndex + 1 < markers.size()) {
    const auto &next = markers[area.endMarkerIndex + 1];
    const auto &end = markers[area.endMarkerIndex];
    if (sameKeyframeLane(next, end)) {
      maxDelta = std::min(maxDelta, next.frame - 1.0 - area.endFrame);
    }
  }
  return std::clamp(rawDeltaFrames, minDelta, maxDelta);
}

double keyframeAreaEdgeTargetFrame(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const KeyframeAreaVisual &area, const KeyframeAreaHitPart part,
    const double rawTargetFrame, const double maxFrame) {
  if (part == KeyframeAreaHitPart::LeftEdge) {
    double minFrame = 0.0;
    if (area.startMarkerIndex > 0) {
      const auto &prev = markers[area.startMarkerIndex - 1];
      const auto &start = markers[area.startMarkerIndex];
      if (sameKeyframeLane(prev, start)) {
        minFrame = prev.frame + 1.0;
      }
    }
    return std::clamp(rawTargetFrame, minFrame, area.endFrame - 1.0);
  }

  if (part == KeyframeAreaHitPart::RightEdge) {
    double maxAllowedFrame = maxFrame;
    if (area.endMarkerIndex + 1 < markers.size()) {
      const auto &next = markers[area.endMarkerIndex + 1];
      const auto &end = markers[area.endMarkerIndex];
      if (sameKeyframeLane(next, end)) {
        maxAllowedFrame = next.frame - 1.0;
      }
    }
    return std::clamp(rawTargetFrame, area.startFrame + 1.0, maxAllowedFrame);
  }

  return rawTargetFrame;
}

QString keyframeSelectionKey(const LayerID &layerId,
                             const QString &propertyPath, const qint64 frame) {
  return QStringLiteral("%1|%2|%3")
      .arg(layerId.toString(), propertyPath, QString::number(frame));
}

struct TimelineLayerStateSnapshot {
  LayerID layerId;
  qint64 inPoint = 0;
  qint64 outPoint = 0;
  qint64 startTime = 0;
  QVector<KeyframePropertySnapshot> keyframes;
};

QVector<KeyframePropertyRef> collectAnimatablePropertyRefs(
    const ArtifactAbstractLayerPtr &layer) {
  QVector<KeyframePropertyRef> refs;
  if (!layer) {
    return refs;
  }

  QSet<QString> seen;
  for (const auto &group : layer->getLayerPropertyGroups()) {
    if (ArtifactTimelineKeyframeModel::shouldHideTimelinePropertyGroup(group)) {
      continue;
    }
    for (const auto &property : group.sortedProperties()) {
      if (!property || !property->isAnimatable()) {
        continue;
      }
      const QString key =
          QStringLiteral("%1|%2").arg(layer->id().toString(), property->getName());
      if (seen.contains(key)) {
        continue;
      }
      seen.insert(key);
      refs.push_back({layer->id(), property->getName()});
    }
  }
  const QJsonObject deformation = layer->deformation2DData();
  const QString controlsKey =
      LayerAbstractUtilities::deformationControlsKey(
          deformation.value(QStringLiteral("mode")).toString());
  for (const QJsonValue& value : deformation.value(controlsKey).toArray()) {
    const QString id = value.toObject().value(QStringLiteral("id")).toString();
    if (id.isEmpty()) continue;
    QStringList fields{QStringLiteral("x"), QStringLiteral("y")};
    if (controlsKey == QStringLiteral("pins")) {
      fields.append(QStringLiteral("rotation"));
      fields.append(QStringLiteral("weight"));
    }
    for (const QString& axis : fields) {
      const QString path = QStringLiteral("deformation2D.%1.%2").arg(id, axis);
      const auto property = findLayerPropertyByPath(layer, path);
      if (!property || !property->isAnimatable()) continue;
      const QString key = QStringLiteral("%1|%2")
                              .arg(layer->id().toString(), path);
      if (seen.contains(key)) continue;
      seen.insert(key);
      refs.push_back({layer->id(), path});
    }
  }
  return refs;
}

QVector<KeyframePropertyRef> collectPropertyRefsFromMarkers(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers) {
  QVector<KeyframePropertyRef> refs;
  QSet<QString> seen;
  for (const auto &marker : markers) {
    const QString key = QStringLiteral("%1|%2")
                            .arg(marker.layerId.toString(), marker.propertyPath);
    if (seen.contains(key)) {
      continue;
    }
    seen.insert(key);
    refs.push_back({marker.layerId, marker.propertyPath});
  }
  return refs;
}

QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>
neighborMarkersForSelection(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const QSet<QString> &selectedKeys) {
  QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> out;
  QHash<QString, QVector<int>> groups;
  for (int i = 0; i < markers.size(); ++i) {
    const auto &marker = markers[i];
    const QString key =
        keyframeSelectionKey(marker.layerId, marker.propertyPath,
                             static_cast<qint64>(std::llround(marker.frame)));
    groups[QStringLiteral("%1|%2").arg(marker.layerId.toString(), marker.propertyPath)]
        .push_back(i);
    if (selectedKeys.contains(key)) {
      out.push_back(marker);
    }
  }

  QSet<int> extraIndices;
  for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
    const auto &indices = it.value();
    for (int i = 0; i < indices.size(); ++i) {
      const int markerIndex = indices[i];
      const auto &marker = markers[markerIndex];
      const QString key =
          keyframeSelectionKey(marker.layerId, marker.propertyPath,
                               static_cast<qint64>(std::llround(marker.frame)));
      if (!selectedKeys.contains(key)) {
        continue;
      }
      if (i > 0) {
        extraIndices.insert(indices[i - 1]);
      }
      if (i + 1 < indices.size()) {
        extraIndices.insert(indices[i + 1]);
      }
    }
  }

  for (const int index : extraIndices) {
    if (index >= 0 && index < markers.size()) {
      out.push_back(markers[index]);
    }
  }

  std::sort(out.begin(), out.end(), [](const auto &lhs, const auto &rhs) {
    if (lhs.layerId != rhs.layerId) {
      return lhs.layerId.toString() < rhs.layerId.toString();
    }
    if (lhs.propertyPath != rhs.propertyPath) {
      return lhs.propertyPath < rhs.propertyPath;
    }
    return lhs.frame < rhs.frame;
  });
  out.erase(std::unique(out.begin(), out.end(), [](const auto &lhs, const auto &rhs) {
              return lhs.layerId == rhs.layerId &&
                     lhs.propertyPath == rhs.propertyPath &&
                     std::abs(lhs.frame - rhs.frame) < 0.0001;
            }),
            out.end());
  return out;
}

QVector<KeyframePropertySnapshot> captureKeyframePropertySnapshots(
    const ArtifactCompositionPtr &composition,
    const QVector<KeyframePropertyRef> &refs) {
  QVector<KeyframePropertySnapshot> snapshots;
  if (!composition || refs.isEmpty()) {
    return snapshots;
  }

  QSet<QString> seen;
  for (const auto &ref : refs) {
    const QString key =
        QStringLiteral("%1|%2").arg(ref.layerId.toString(), ref.propertyPath);
    if (seen.contains(key)) {
      continue;
    }
    seen.insert(key);

    const auto layer = composition->layerById(ref.layerId);
    if (!layer) {
      continue;
    }
    const auto property = findLayerPropertyByPath(layer, ref.propertyPath);
    if (!property) {
      continue;
    }

    snapshots.push_back(KeyframePropertySnapshot{
        ref.layerId, ref.propertyPath, property->getKeyFrames(), property->isAnimatable()});
  }

  return snapshots;
}

bool applyKeyframePropertySnapshots(
    const ArtifactCompositionPtr &composition,
    const QVector<KeyframePropertySnapshot> &snapshots) {
  if (!composition || snapshots.isEmpty()) {
    return false;
  }

  for (const auto &snapshot : snapshots) {
    const auto layer = composition->layerById(snapshot.layerId);
    if (!layer || !findLayerPropertyByPath(layer, snapshot.propertyPath)) {
      return false;
    }
  }

  QSet<QString> changedLayerKeys;
  QVector<LayerID> changedLayers;
  const int64_t scale = timelineFrameRateScale(composition);

  for (const auto &snapshot : snapshots) {
    const auto layer = composition->layerById(snapshot.layerId);
    const auto property = findLayerPropertyByPath(layer, snapshot.propertyPath);

    property->clearKeyFrames();
    for (const auto &keyframe : snapshot.keyframes) {
      property->addKeyFrame(RationalTime(keyframe.time.rescaledTo(scale), scale), keyframe.value,
                            keyframe.interpolation, keyframe.cp1_x,
                            keyframe.cp1_y, keyframe.cp2_x, keyframe.cp2_y,
                            keyframe.roving);
      const RationalTime restoredTime(keyframe.time.rescaledTo(scale), scale);
      property->setKeyFrameAnchorAt(restoredTime, keyframe.anchor);
      property->setKeyFrameColorLabelAt(restoredTime, keyframe.colorLabel);
      property->setKeyFrameSoftAt(restoredTime, keyframe.soft);
    }
    property->setAnimatable(snapshot.animatable);
    if (snapshot.propertyPath.startsWith(QStringLiteral("deformation2D."))) {
      layer->syncDeformation2DControlProperty(snapshot.propertyPath);
    }
    layer->setDirty(LayerDirtyFlag::Property);

    const QString layerKey = layer->id().toString();
    if (!changedLayerKeys.contains(layerKey)) {
      changedLayerKeys.insert(layerKey);
      changedLayers.push_back(layer->id());
    }
  }

  for (const auto &layerId : changedLayers) {
    const auto layer = composition->layerById(layerId);
    if (!layer) return false;
    layer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{composition->id().toString(), layer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
  }
  return true;
}

void shiftAnimatableLayerKeyframes(const ArtifactCompositionPtr &composition,
                                   const ArtifactAbstractLayerPtr &layer,
                                   const qint64 frameDelta) {
  if (!composition || !layer || frameDelta == 0) {
    return;
  }

  const int64_t scale = timelineFrameRateScale(composition);

  for (const auto &group : layer->getLayerPropertyGroups()) {
    if (ArtifactTimelineKeyframeModel::shouldHideTimelinePropertyGroup(group)) {
      continue;
    }
    for (const auto &property : group.sortedProperties()) {
      if (!property || !property->isAnimatable()) {
        continue;
      }

      const auto keyframes = property->getKeyFrames();
      if (keyframes.empty()) {
        continue;
      }

      property->clearKeyFrames();
      for (const auto &keyframe : keyframes) {
        const int64_t oldFrame = keyframe.time.rescaledTo(scale);
        const int64_t newFrame = std::max<int64_t>(0, oldFrame + frameDelta);
        property->addKeyFrame(
            RationalTime(newFrame, scale),
            keyframe.value.isValid() ? keyframe.value : property->getValue(),
            keyframe.interpolation, keyframe.cp1_x, keyframe.cp1_y,
            keyframe.cp2_x, keyframe.cp2_y, keyframe.roving);
        const RationalTime newTime(newFrame, scale);
        property->setKeyFrameAnchorAt(newTime, keyframe.anchor);
        property->setKeyFrameColorLabelAt(newTime, keyframe.colorLabel);
        property->setKeyFrameSoftAt(newTime, keyframe.soft);
      }
    }
  }
  const QJsonObject deformation = layer->deformation2DData();
  const QString controlsKey =
      LayerAbstractUtilities::deformationControlsKey(
          deformation.value(QStringLiteral("mode")).toString());
  for (const QJsonValue& value : deformation.value(controlsKey).toArray()) {
    const QString id = value.toObject().value(QStringLiteral("id")).toString();
    QStringList fields{QStringLiteral("x"), QStringLiteral("y")};
    if (controlsKey == QStringLiteral("pins")) {
      fields.append(QStringLiteral("rotation"));
      fields.append(QStringLiteral("weight"));
    }
    for (const QString& axis : fields) {
      const QString path = QStringLiteral("deformation2D.%1.%2").arg(id, axis);
      if (const auto property = findLayerPropertyByPath(layer, path)) {
        if (property->isAnimatable()) {
          const auto keyframes = property->getKeyFrames();
          property->clearKeyFrames();
          for (const auto& keyframe : keyframes) {
            const int64_t oldFrame = keyframe.time.rescaledTo(scale);
            const int64_t newFrame = std::max<int64_t>(
                0, oldFrame + frameDelta);
            const RationalTime newTime(newFrame, scale);
            property->addKeyFrame(
                newTime, keyframe.value, keyframe.interpolation,
                keyframe.cp1_x, keyframe.cp1_y, keyframe.cp2_x,
                keyframe.cp2_y, keyframe.roving);
            property->setKeyFrameAnchorAt(newTime, keyframe.anchor);
            property->setKeyFrameColorLabelAt(newTime, keyframe.colorLabel);
            property->setKeyFrameSoftAt(newTime, keyframe.soft);
          }
          layer->syncDeformation2DControlProperty(path);
        }
      }
    }
  }
}

TimelineLayerStateSnapshot captureTimelineLayerStateSnapshot(
    const ArtifactCompositionPtr &composition, const ArtifactAbstractLayerPtr &layer) {
  TimelineLayerStateSnapshot snapshot;
  if (!composition || !layer) {
    return snapshot;
  }

  snapshot.layerId = layer->id();
  snapshot.inPoint = layer->inPoint().framePosition();
  snapshot.outPoint = layer->outPoint().framePosition();
  snapshot.startTime = layer->startTime().framePosition();
  snapshot.keyframes = captureKeyframePropertySnapshots(
      composition, collectAnimatablePropertyRefs(layer));
  return snapshot;
}

QVector<TimelineLayerStateSnapshot> captureTimelineLayerStateSnapshots(
    const ArtifactCompositionPtr &composition,
    const QVector<ArtifactAbstractLayerPtr> &layers) {
  QVector<TimelineLayerStateSnapshot> snapshots;
  if (!composition || layers.isEmpty()) {
    return snapshots;
  }

  snapshots.reserve(layers.size());
  for (const auto &layer : layers) {
    if (!layer) {
      continue;
    }
    snapshots.push_back(captureTimelineLayerStateSnapshot(composition, layer));
  }
  return snapshots;
}

bool restoreTimelineLayerStateSnapshot(
    const ArtifactCompositionPtr &composition,
    const TimelineLayerStateSnapshot &snapshot) {
  if (!composition || snapshot.layerId.isNil()) {
    return false;
  }

  const auto layer = composition->layerById(snapshot.layerId);
  if (!layer) {
    return false;
  }

  const int64_t oldInPoint = layer->inPoint().framePosition();
  const int64_t oldOutPoint = layer->outPoint().framePosition();
  const int64_t oldStartTime = layer->startTime().framePosition();
  layer->setInPoint(FramePosition(snapshot.inPoint));
  layer->setOutPoint(FramePosition(snapshot.outPoint));
  layer->setStartTime(FramePosition(snapshot.startTime));

  if (!snapshot.keyframes.isEmpty()) {
    if (applyKeyframePropertySnapshots(composition, snapshot.keyframes)) {
      return true;
    }
    layer->setInPoint(FramePosition(oldInPoint));
    layer->setOutPoint(FramePosition(oldOutPoint));
    layer->setStartTime(FramePosition(oldStartTime));
    layer->changed();
    for (const auto &keyframeSnapshot : snapshot.keyframes) {
      if (keyframeSnapshot.propertyPath.startsWith(
              QStringLiteral("deformation2D."))) {
        layer->syncDeformation2DControlProperty(
            keyframeSnapshot.propertyPath);
      }
    }
    return false;
  }

  layer->changed();
  ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
      LayerChangedEvent{composition->id().toString(), layer->id().toString(),
                        LayerChangedEvent::ChangeType::Modified});
  return true;
}

bool restoreTimelineLayerStateSnapshots(
    const ArtifactCompositionPtr &composition,
    const QVector<TimelineLayerStateSnapshot> &snapshots) {
  if (!composition || snapshots.isEmpty()) {
    return false;
  }

  bool succeeded = true;
  for (const auto &snapshot : snapshots) {
    succeeded = restoreTimelineLayerStateSnapshot(composition, snapshot) && succeeded;
  }
  return succeeded;
}

ArtifactCompositionPtr lookupTimelineComposition(const CompositionID &compositionId) {
  auto *svc = ArtifactProjectService::instance();
  if (!svc) {
    return nullptr;
  }

  auto result = svc->findComposition(compositionId);
  if (!result.success) {
    return nullptr;
  }
  return result.ptr.lock();
}

QVector<ArtifactAbstractLayerPtr> collectRippleLaterLayers(
    const ArtifactCompositionPtr &composition, const LayerID &targetLayerId,
    const qint64 boundaryFrame) {
  QVector<ArtifactAbstractLayerPtr> layers;
  if (!composition) {
    return layers;
  }

  for (const auto &layer : composition->allLayer()) {
    if (!layer || layer->id() == targetLayerId || layer->isLocked()) {
      continue;
    }
    if (layer->inPoint().framePosition() < boundaryFrame) {
      continue;
    }
    layers.push_back(layer);
  }
  return layers;
}

bool applyTimelineRippleTrimOut(const CompositionID &compositionId,
                                const QString &layerIdText,
                                const qint64 currentFrame) {
  if (layerIdText.trimmed().isEmpty()) {
    return false;
  }

  const auto composition = lookupTimelineComposition(compositionId);
  if (!composition) {
    return false;
  }

  const auto layer = composition->layerById(LayerID(layerIdText));
  if (!layer) {
    return false;
  }

  const qint64 oldInPoint = layer->inPoint().framePosition();
  const qint64 oldOutPoint = layer->outPoint().framePosition();
  const qint64 newOutPoint =
      std::max<qint64>(oldInPoint + 1, currentFrame);
  const qint64 oldDuration = std::max<qint64>(1, oldOutPoint - oldInPoint);
  const qint64 newDuration = std::max<qint64>(1, newOutPoint - oldInPoint);
  const qint64 rippleDelta = newDuration - oldDuration;

  const auto rippleLayers =
      collectRippleLaterLayers(composition, layer->id(), oldOutPoint);

  if (!applyTimelineLayerRangeEdit(layer, oldInPoint, newDuration, false)) {
    return false;
  }

  if (rippleDelta == 0 || rippleLayers.isEmpty()) {
    return true;
  }

  for (const auto &rippleLayer : rippleLayers) {
    if (!rippleLayer) {
      continue;
    }

    const qint64 followerOldIn = rippleLayer->inPoint().framePosition();
    const qint64 followerOldOut = rippleLayer->outPoint().framePosition();
    const qint64 followerOldStart = rippleLayer->startTime().framePosition();
    const qint64 followerNewIn =
        std::max<qint64>(0, followerOldIn + rippleDelta);
    const qint64 actualDelta = followerNewIn - followerOldIn;
    if (actualDelta == 0) {
      continue;
    }

    rippleLayer->setInPoint(FramePosition(followerNewIn));
    rippleLayer->setOutPoint(FramePosition(
        std::max<qint64>(followerNewIn + 1, followerOldOut + actualDelta)));
    // target 側の applyTimelineLayerRangeEdit と整合させるため、startTime も
    // in/out と同じ delta で移動させる。これを忘れると follower の内部タイミング
    // （source clip の再生開始位置）が in/out だけズレて破綻する。
    rippleLayer->setStartTime(
        FramePosition(std::max<qint64>(0, followerOldStart + actualDelta)));
    shiftAnimatableLayerKeyframes(composition, rippleLayer, actualDelta);
    rippleLayer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{compositionId.toString(), rippleLayer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
  }

  return true;
}

// Phase 2: Ripple Trim In
// 再生ヘッド位置で target の inPoint を詰め、後続レイヤーを前に詰める。
// delta = newInPoint - oldInPoint（負方向に詰める = follower を前に詰める）。
// target 側の keyframe は inPoint の移動に追従させる（Trim In の標準挙動）。
bool applyTimelineRippleTrimIn(const CompositionID &compositionId,
                               const QString &layerIdText,
                               const qint64 currentFrame) {
  if (layerIdText.trimmed().isEmpty()) {
    return false;
  }

  const auto composition = lookupTimelineComposition(compositionId);
  if (!composition) {
    return false;
  }

  const auto layer = composition->layerById(LayerID(layerIdText));
  if (!layer) {
    return false;
  }

  const qint64 oldInPoint = layer->inPoint().framePosition();
  const qint64 oldOutPoint = layer->outPoint().framePosition();
  const qint64 oldDuration = std::max<qint64>(1, oldOutPoint - oldInPoint);
  // newInPoint は [oldInPoint, oldOutPoint-1] にクランプする。
  const qint64 newInPoint =
      std::max<qint64>(oldInPoint,
                       std::min<qint64>(oldOutPoint - 1, currentFrame));
  // inPoint を後ろに詰めた分だけ、後続を前に詰める（負方向）。
  const qint64 rippleDelta = -(newInPoint - oldInPoint);

  const auto rippleLayers =
      collectRippleLaterLayers(composition, layer->id(), oldInPoint);

  // target 側: inPoint を詰める。keyframe も追従させる（preserveExistingDuration=true
  // で inPoint を動かすと、内部で keyframe shift が走る）。ただし duration は保持
  // されてしまうため、その直後に outPoint を元位置に戻して duration を縮める。
  // ただし applyTimelineLayerRangeEdit は1回の呼び出しで in/out 両方を設定するため、
  // ここでは専用に in/out/startTime/keyframe を設定する。
  const qint64 newOutPoint = oldOutPoint; // outPoint は動かさない（前詰め）
  const qint64 inPointDelta = newInPoint - oldInPoint;

  layer->setInPoint(FramePosition(newInPoint));
  layer->setOutPoint(FramePosition(newOutPoint));
  if (inPointDelta != 0) {
    const qint64 oldStartTime = layer->startTime().framePosition();
    layer->setStartTime(FramePosition(std::max<qint64>(0, oldStartTime + inPointDelta)));
    // target の keyframe も同じ delta で追従させる。
    shiftAnimatableLayerKeyframes(composition, layer, inPointDelta);
    layer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{compositionId.toString(), layer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
  }

  if (rippleDelta == 0 || rippleLayers.isEmpty()) {
    return true;
  }

  for (const auto &rippleLayer : rippleLayers) {
    if (!rippleLayer) {
      continue;
    }

    const qint64 followerOldIn = rippleLayer->inPoint().framePosition();
    const qint64 followerOldOut = rippleLayer->outPoint().framePosition();
    const qint64 followerOldStart = rippleLayer->startTime().framePosition();
    const qint64 followerNewIn =
        std::max<qint64>(0, followerOldIn + rippleDelta);
    const qint64 actualDelta = followerNewIn - followerOldIn;
    if (actualDelta == 0) {
      continue;
    }

    rippleLayer->setInPoint(FramePosition(followerNewIn));
    rippleLayer->setOutPoint(FramePosition(
        std::max<qint64>(followerNewIn + 1, followerOldOut + actualDelta)));
    rippleLayer->setStartTime(
        FramePosition(std::max<qint64>(0, followerOldStart + actualDelta)));
    shiftAnimatableLayerKeyframes(composition, rippleLayer, actualDelta);
    rippleLayer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{compositionId.toString(), rippleLayer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
  }

  return true;
}

// Phase 2: Ripple Delete (Close Gap)
// target レイヤーを 0 幅に潰して実質削除状態にし、後続レイヤーを duration 分だけ前に詰める。
// レイヤー自体は完全削除せず in/out を同一フレームに潰すだけなので、Undo は
// snapshot 復元（in/out/startTime/keyframe）で安全に完結する。完全削除が必要な場合は
// 既存の「Delete Layer」（removeLayerFromComposition）を使う。
bool applyTimelineRippleDelete(const CompositionID &compositionId,
                               const QString &layerIdText) {
  if (layerIdText.trimmed().isEmpty()) {
    return false;
  }

  const auto composition = lookupTimelineComposition(compositionId);
  if (!composition) {
    return false;
  }

  const auto layer = composition->layerById(LayerID(layerIdText));
  if (!layer) {
    return false;
  }

  const qint64 oldInPoint = layer->inPoint().framePosition();
  const qint64 oldOutPoint = layer->outPoint().framePosition();
  const qint64 oldDuration = std::max<qint64>(1, oldOutPoint - oldInPoint);
  const qint64 rippleDelta = -oldDuration; // 後続を前に詰める

  const auto rippleLayers =
      collectRippleLaterLayers(composition, layer->id(), oldInPoint);

  // target を 0 幅に潰す（in/out を oldInPoint に一致させる）。
  layer->setInPoint(FramePosition(oldInPoint));
  layer->setOutPoint(FramePosition(oldInPoint + 1));
  layer->changed();
  ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
      LayerChangedEvent{compositionId.toString(), layer->id().toString(),
                        LayerChangedEvent::ChangeType::Modified});

  if (rippleDelta == 0 || rippleLayers.isEmpty()) {
    return true;
  }

  for (const auto &rippleLayer : rippleLayers) {
    if (!rippleLayer) {
      continue;
    }

    const qint64 followerOldIn = rippleLayer->inPoint().framePosition();
    const qint64 followerOldOut = rippleLayer->outPoint().framePosition();
    const qint64 followerOldStart = rippleLayer->startTime().framePosition();
    const qint64 followerNewIn =
        std::max<qint64>(0, followerOldIn + rippleDelta);
    const qint64 actualDelta = followerNewIn - followerOldIn;
    if (actualDelta == 0) {
      continue;
    }

    rippleLayer->setInPoint(FramePosition(followerNewIn));
    rippleLayer->setOutPoint(FramePosition(
        std::max<qint64>(followerNewIn + 1, followerOldOut + actualDelta)));
    rippleLayer->setStartTime(
        FramePosition(std::max<qint64>(0, followerOldStart + actualDelta)));
    shiftAnimatableLayerKeyframes(composition, rippleLayer, actualDelta);
    rippleLayer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{compositionId.toString(), rippleLayer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
  }

  return true;
}

class RippleTrimOutCommand final : public UndoCommand {
public:
  RippleTrimOutCommand(CompositionID compositionId, LayerID layerId,
                       qint64 currentFrame,
                       QVector<TimelineLayerStateSnapshot> beforeSnapshots)
      : compositionId_(std::move(compositionId)),
        layerId_(std::move(layerId)), currentFrame_(currentFrame),
        beforeSnapshots_(std::move(beforeSnapshots)) {}

  void undo() override {
    const auto composition = lookupTimelineComposition(compositionId_);
    lastOperationSucceeded_ = composition &&
        restoreTimelineLayerStateSnapshots(composition, beforeSnapshots_);
    if (!lastOperationSucceeded_) return;
    if (auto *mgr = UndoManager::instance()) {
      mgr->notifyAnythingChanged();
    }
  }

  void redo() override {
    lastOperationSucceeded_ = applyTimelineRippleTrimOut(
        compositionId_, layerId_.toString(), currentFrame_);
    if (lastOperationSucceeded_) {
      if (auto *mgr = UndoManager::instance()) {
        mgr->notifyAnythingChanged();
      }
    }
  }

  QString label() const override { return QStringLiteral("Ripple Trim Out"); }

private:
  CompositionID compositionId_;
  LayerID layerId_;
  qint64 currentFrame_ = 0;
  QVector<TimelineLayerStateSnapshot> beforeSnapshots_;
  bool lastOperationSucceeded_ = true;
};

// Phase 2: Ripple Trim In の Undo コマンド。
// 構造は RippleTrimOutCommand と同じ。target + followers を1コマンドに束ねる。
class RippleTrimInCommand final : public UndoCommand {
public:
  RippleTrimInCommand(CompositionID compositionId, LayerID layerId,
                      qint64 currentFrame,
                      QVector<TimelineLayerStateSnapshot> beforeSnapshots)
      : compositionId_(std::move(compositionId)),
        layerId_(std::move(layerId)), currentFrame_(currentFrame),
        beforeSnapshots_(std::move(beforeSnapshots)) {}

  void undo() override {
    const auto composition = lookupTimelineComposition(compositionId_);
    lastOperationSucceeded_ = composition &&
        restoreTimelineLayerStateSnapshots(composition, beforeSnapshots_);
    if (!lastOperationSucceeded_) return;
    if (auto *mgr = UndoManager::instance()) {
      mgr->notifyAnythingChanged();
    }
  }

  void redo() override {
    lastOperationSucceeded_ = applyTimelineRippleTrimIn(
        compositionId_, layerId_.toString(), currentFrame_);
    if (lastOperationSucceeded_) {
      if (auto *mgr = UndoManager::instance()) {
        mgr->notifyAnythingChanged();
      }
    }
  }

  QString label() const override { return QStringLiteral("Ripple Trim In"); }

private:
  CompositionID compositionId_;
  LayerID layerId_;
  qint64 currentFrame_ = 0;
  QVector<TimelineLayerStateSnapshot> beforeSnapshots_;
  bool lastOperationSucceeded_ = true;
};

// Phase 2: Ripple Delete (Close Gap) の Undo コマンド。
// target を 0 幅に潰す方式なので、snapshot 復元で target も復元される。
class RippleDeleteCommand final : public UndoCommand {
public:
  RippleDeleteCommand(CompositionID compositionId, LayerID layerId,
                      QVector<TimelineLayerStateSnapshot> beforeSnapshots)
      : compositionId_(std::move(compositionId)),
        layerId_(std::move(layerId)),
        beforeSnapshots_(std::move(beforeSnapshots)) {}

  void undo() override {
    const auto composition = lookupTimelineComposition(compositionId_);
    lastOperationSucceeded_ = composition &&
        restoreTimelineLayerStateSnapshots(composition, beforeSnapshots_);
    if (!lastOperationSucceeded_) return;
    if (auto *mgr = UndoManager::instance()) {
      mgr->notifyAnythingChanged();
    }
  }

  void redo() override {
    lastOperationSucceeded_ = applyTimelineRippleDelete(
        compositionId_, layerId_.toString());
    if (lastOperationSucceeded_) {
      if (auto *mgr = UndoManager::instance()) {
        mgr->notifyAnythingChanged();
      }
    }
  }

  QString label() const override { return QStringLiteral("Ripple Delete"); }

private:
  CompositionID compositionId_;
  LayerID layerId_;
  QVector<TimelineLayerStateSnapshot> beforeSnapshots_;
  bool lastOperationSucceeded_ = true;
};

bool applyTimelineLayerSlide(const CompositionID &compositionId,
                             const QString &layerIdText,
                             const qint64 newStartFrame) {
  if (layerIdText.trimmed().isEmpty()) {
    return false;
  }

  const auto composition = lookupTimelineComposition(compositionId);
  if (!composition) {
    return false;
  }

  const auto layer = composition->layerById(LayerID(layerIdText));
  if (!layer || layer->isTimingLocked()) {
    return false;
  }

  const qint64 oldInPoint = layer->inPoint().framePosition();
  const qint64 oldOutPoint = layer->outPoint().framePosition();
  const qint64 oldDuration = std::max<qint64>(1, oldOutPoint - oldInPoint);
  const qint64 inPoint = std::max<qint64>(0, newStartFrame);
  const qint64 outPoint = std::max<qint64>(inPoint + 1, inPoint + oldDuration);
  const qint64 inPointDelta = inPoint - oldInPoint;

  layer->setInPoint(FramePosition(inPoint));
  layer->setOutPoint(FramePosition(outPoint));

  if (inPointDelta != 0) {
    shiftAnimatableLayerKeyframes(composition, layer, inPointDelta);
  }

  layer->changed();
  ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
      LayerChangedEvent{compositionId.toString(), layerIdText,
                        LayerChangedEvent::ChangeType::Modified});
  return true;
}

class SlideClipCommand final : public UndoCommand {
public:
  SlideClipCommand(CompositionID compositionId, LayerID layerId,
                   qint64 newStartFrame,
                   QVector<TimelineLayerStateSnapshot> beforeSnapshots)
      : compositionId_(std::move(compositionId)),
        layerId_(std::move(layerId)), newStartFrame_(newStartFrame),
        beforeSnapshots_(std::move(beforeSnapshots)) {}

  void undo() override {
    const auto composition = lookupTimelineComposition(compositionId_);
    lastOperationSucceeded_ = composition &&
        restoreTimelineLayerStateSnapshots(composition, beforeSnapshots_);
    if (!lastOperationSucceeded_) return;
    if (auto *mgr = UndoManager::instance()) {
      mgr->notifyAnythingChanged();
    }
  }

  void redo() override {
    lastOperationSucceeded_ = applyTimelineLayerSlide(
        compositionId_, layerId_.toString(), newStartFrame_);
    if (lastOperationSucceeded_) {
      if (auto *mgr = UndoManager::instance()) {
        mgr->notifyAnythingChanged();
      }
    }
  }

  QString label() const override { return QStringLiteral("Slide Clip"); }

private:
  CompositionID compositionId_;
  LayerID layerId_;
  qint64 newStartFrame_ = 0;
  QVector<TimelineLayerStateSnapshot> beforeSnapshots_;
  bool lastOperationSucceeded_ = true;
};

bool pushTimelineKeyframeSnapshotWithRollback(
    UndoManager *manager,
    std::unique_ptr<TimelineKeyframeSnapshotCommand> command,
    const ArtifactCompositionPtr &composition,
    const QVector<KeyframePropertySnapshot> &beforeSnapshots) {
  if (!manager || manager->push(std::move(command))) {
    return true;
  }
  applyKeyframePropertySnapshots(composition, beforeSnapshots);
  return false;
}

QVector<int> selectedMarkerIndices(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>
        &markers) {
  QVector<int> indices;
  for (int i = 0; i < markers.size(); ++i) {
    if (markers[i].selected) {
      indices.push_back(i);
    }
  }
  return indices;
}

void applyMarkerSelectionFlags(
    QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const QSet<QString> &selectedKeys) {
  for (auto &marker : markers) {
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    marker.selected = selectedKeys.contains(
        keyframeSelectionKey(marker.layerId, marker.propertyPath, frame));
  }
}

QSet<QString> markerSelectionKeys(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>
        &markers) {
  QSet<QString> keys;
  keys.reserve(markers.size());
  for (const auto &marker : markers) {
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    keys.insert(keyframeSelectionKey(marker.layerId, marker.propertyPath, frame));
  }
  return keys;
}

bool reconcileMarkerSelection(
    QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    QSet<QString> &selectedKeys) {
  const QSet<QString> visibleKeys = markerSelectionKeys(markers);
  QSet<QString> nextSelection;
  nextSelection.reserve(selectedKeys.size());
  for (const auto &key : selectedKeys) {
    if (visibleKeys.contains(key)) {
      nextSelection.insert(key);
    }
  }
  const bool changed = nextSelection != selectedKeys;
  selectedKeys = std::move(nextSelection);
  applyMarkerSelectionFlags(markers, selectedKeys);
  return changed;
}

bool sameTrackClipVisual(
    const ArtifactTimelineTrackPainterView::TrackClipVisual &lhs,
    const ArtifactTimelineTrackPainterView::TrackClipVisual &rhs) {
  const auto sameImages = [](const QVector<QImage>& left,
                             const QVector<QImage>& right) {
    if (left.size() != right.size()) {
      return false;
    }
    for (int i = 0; i < left.size(); ++i) {
      if (left[i].cacheKey() != right[i].cacheKey()) {
        return false;
      }
    }
    return true;
  };
  const bool sameImageThumbnail =
      lhs.imageThumbnail.cacheKey() == rhs.imageThumbnail.cacheKey();
  return lhs.clipId == rhs.clipId && lhs.layerId == rhs.layerId &&
         lhs.transitionSourceLayerIds == rhs.transitionSourceLayerIds &&
         lhs.trackIndex == rhs.trackIndex &&
         std::abs(lhs.startFrame - rhs.startFrame) < 0.0001 &&
         std::abs(lhs.durationFrame - rhs.durationFrame) < 0.0001 &&
         std::abs(lhs.trimMinStartFrame - rhs.trimMinStartFrame) < 0.0001 &&
         std::abs(lhs.trimMaxEndFrame - rhs.trimMaxEndFrame) < 0.0001 &&
         lhs.hasTrimSourceRange == rhs.hasTrimSourceRange &&
         lhs.title == rhs.title && lhs.fillColor == rhs.fillColor &&
         lhs.kind == rhs.kind &&
         lhs.sourceState == rhs.sourceState &&
         lhs.audioFadeInFrames == rhs.audioFadeInFrames &&
         lhs.audioFadeOutFrames == rhs.audioFadeOutFrames &&
         lhs.audioClipGainDb == rhs.audioClipGainDb &&
         lhs.audioPan == rhs.audioPan &&
         lhs.audioPlaybackRate == rhs.audioPlaybackRate &&
         lhs.audioReversed == rhs.audioReversed &&
         lhs.audioMuted == rhs.audioMuted &&
         lhs.videoHasAudio == rhs.videoHasAudio &&
         lhs.videoSourceStartFrame == rhs.videoSourceStartFrame &&
         lhs.videoSourceIdentity == rhs.videoSourceIdentity &&
         lhs.textFontFamily == rhs.textFontFamily &&
         lhs.textFontSize == rhs.textFontSize &&
         lhs.shapePathVertices == rhs.shapePathVertices &&
         lhs.shapePathClosed == rhs.shapePathClosed &&
         sameImages(lhs.videoThumbnails, rhs.videoThumbnails) &&
         sameImageThumbnail &&
         lhs.selected == rhs.selected &&
         lhs.waveformPeaks == rhs.waveformPeaks &&
         lhs.waveformRms == rhs.waveformRms;
}

bool sameKeyframeMarkerVisual(
    const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &lhs,
    const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &rhs) {
  return lhs.layerId == rhs.layerId && lhs.propertyPath == rhs.propertyPath &&
         lhs.trackIndex == rhs.trackIndex &&
         std::abs(lhs.frame - rhs.frame) < 0.0001 &&
         lhs.laneIndex == rhs.laneIndex && lhs.laneCount == rhs.laneCount &&
         lhs.selectedLayer == rhs.selectedLayer &&
         lhs.selected == rhs.selected && lhs.eased == rhs.eased &&
         lhs.incomingEased == rhs.incomingEased &&
         lhs.outgoingEased == rhs.outgoingEased &&
         lhs.incomingBezier == rhs.incomingBezier &&
         lhs.outgoingBezier == rhs.outgoingBezier &&
         lhs.bezier == rhs.bezier &&
         lhs.roving == rhs.roving && lhs.soft == rhs.soft &&
         lhs.interpolation == rhs.interpolation &&
         lhs.anchor == rhs.anchor &&
         lhs.color == rhs.color && lhs.label == rhs.label &&
         lhs.value == rhs.value;
}

ArtifactCore::AbstractPropertyPtr findLayerPropertyByPath(
    const ArtifactAbstractLayerPtr &layer, const QString &propertyPath) {
  if (!layer || propertyPath.trimmed().isEmpty()) {
    return {};
  }

  const auto groups = layer->getLayerPropertyGroups();
  for (const auto &group : groups) {
    for (const auto &property : group.sortedProperties()) {
      if (!property) {
        continue;
      }
      if (property->getName() == propertyPath) {
        return property;
      }
    }
  }
  const QStringList parts = propertyPath.split(QLatin1Char('.'));
  if (parts.size() == 3 && parts[0] == QStringLiteral("deformation2D") &&
      (parts[2] == QStringLiteral("x") || parts[2] == QStringLiteral("y") ||
       parts[2] == QStringLiteral("rotation") ||
       parts[2] == QStringLiteral("weight"))) {
    const QJsonObject state = layer->deformation2DData();
    const QString controlsKey =
        LayerAbstractUtilities::deformationControlsKey(
            state.value(QStringLiteral("mode")).toString());
    if ((parts[2] == QStringLiteral("rotation") ||
         parts[2] == QStringLiteral("weight")) &&
        controlsKey == QStringLiteral("gridControls")) return {};
    for (const QJsonValue& value : state.value(controlsKey).toArray()) {
      const QJsonObject control = value.toObject();
      if (control.value(QStringLiteral("id")).toString() == parts[1]) {
        return layer->persistentLayerProperty(
            propertyPath, ArtifactCore::PropertyType::Float,
            control.value(parts[2]).toDouble(), 100);
      }
    }
  }
  return {};
}

struct SelectedKeyframeRecord {
  LayerID layerId;
  QString propertyPath;
  qint64 originalFrame = 0;
  qint64 targetFrame = 0;
  QVariant value;
  ArtifactCore::InterpolationType interpolation =
      ArtifactCore::InterpolationType::Linear;
  ArtifactCore::KeyFrame::ColorLabel colorLabel =
      ArtifactCore::KeyFrame::ColorLabel::None;
  ArtifactCore::KeyFrame::Anchor anchor =
      ArtifactCore::KeyFrame::Anchor::Absolute;
  float cp1_x = 0.42f;
  float cp1_y = 0.0f;
  float cp2_x = 0.58f;
  float cp2_y = 1.0f;
  bool roving = false;
  bool soft = false;
};

QString selectedKeyframeRecordGroupKey(const SelectedKeyframeRecord &record) {
  return QStringLiteral("%1|%2")
      .arg(record.layerId.toString(), record.propertyPath);
}

QVector<SelectedKeyframeRecord> collectSelectedKeyframeRecords(
    const ArtifactCompositionPtr &composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers) {
  QVector<SelectedKeyframeRecord> records;
  if (!composition || markers.isEmpty()) {
    return records;
  }

  QSet<QString> seen;
  for (const auto &marker : markers) {
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    const QString dedupeKey =
        QStringLiteral("%1|%2|%3")
            .arg(marker.layerId.toString(), marker.propertyPath,
                 QString::number(frame));
    if (seen.contains(dedupeKey)) {
      continue;
    }
    seen.insert(dedupeKey);

    const auto layer = composition->layerById(marker.layerId);
    if (!layer) {
      continue;
    }
    const auto property = findLayerPropertyByPath(layer, marker.propertyPath);
    if (!property || !property->isAnimatable()) {
      continue;
    }

    const RationalTime time(frame, timelineFrameRateScale(composition));
    const auto keyframes = property->getKeyFrames();
    const auto it = std::find_if(keyframes.cbegin(), keyframes.cend(),
                                 [&time](const ArtifactCore::KeyFrame &keyframe) {
                                   return keyframe.time == time;
                                 });
    if (it == keyframes.cend()) {
      continue;
    }

    records.push_back(SelectedKeyframeRecord{
        marker.layerId,
        marker.propertyPath,
        frame,
        frame,
        it->value.isValid() ? it->value : property->getValue(),
        it->interpolation,
        it->colorLabel,
        it->anchor,
        it->cp1_x,
        it->cp1_y,
        it->cp2_x,
        it->cp2_y,
        it->roving,
        it->soft,
    });
  }

  std::sort(records.begin(), records.end(), [](const SelectedKeyframeRecord &lhs,
                                               const SelectedKeyframeRecord &rhs) {
    if (lhs.layerId != rhs.layerId) {
      return lhs.layerId.toString() < rhs.layerId.toString();
    }
    if (lhs.propertyPath != rhs.propertyPath) {
      return lhs.propertyPath < rhs.propertyPath;
    }
    if (lhs.originalFrame != rhs.originalFrame) {
      return lhs.originalFrame < rhs.originalFrame;
    }
    return lhs.targetFrame < rhs.targetFrame;
  });

  return records;
}

QVariant effectiveKeyframeValue(const ArtifactCore::AbstractProperty *property,
                                const ArtifactCore::KeyFrame &keyframe) {
  if (keyframe.value.isValid()) {
    return keyframe.value;
  }
  return property ? property->getValue() : QVariant();
}

bool isPercentScalePropertyPath(const QString &propertyPath) {
  return propertyPath.compare(QStringLiteral("transform.scale.x"),
                              Qt::CaseInsensitive) == 0 ||
         propertyPath.compare(QStringLiteral("transform.scale.y"),
                              Qt::CaseInsensitive) == 0 ||
         propertyPath.endsWith(QStringLiteral(".weight"),
                               Qt::CaseInsensitive);
}

bool isDegreeRotationPropertyPath(const QString &propertyPath) {
  return propertyPath.compare(QStringLiteral("transform.rotation"),
                              Qt::CaseInsensitive) == 0 ||
         propertyPath.endsWith(QStringLiteral(".rotation"),
                               Qt::CaseInsensitive);
}

QString formatTimelinePropertyValue(const QString &propertyPath,
                                    const QVariant &value) {
  bool numeric = false;
  const double numericValue = value.toDouble(&numeric);
  if (!numeric) {
    return value.toString();
  }

  if (isPercentScalePropertyPath(propertyPath)) {
    return QStringLiteral("%1%").arg(
        QLocale::system().toString(numericValue * 100.0, 'f', 0));
  }
  if (isDegreeRotationPropertyPath(propertyPath)) {
    return QStringLiteral("%1 deg").arg(
        QLocale::system().toString(numericValue, 'f', 1));
  }
  return QLocale::system().toString(numericValue, 'f', 3);
}

bool approximatelyEqualValue(const QVariant &lhs, const QVariant &rhs,
                             const ArtifactCore::PropertyType type) {
  switch (type) {
  case ArtifactCore::PropertyType::Float: {
    const double a = lhs.toDouble();
    const double b = rhs.toDouble();
    const double scale = std::max({1.0, std::abs(a), std::abs(b)});
    return std::abs(a - b) <= 0.0001 * scale;
  }
  case ArtifactCore::PropertyType::Integer:
    return lhs.toInt() == rhs.toInt();
  case ArtifactCore::PropertyType::Boolean:
    return lhs.toBool() == rhs.toBool();
  case ArtifactCore::PropertyType::String:
    return lhs.toString() == rhs.toString();
  case ArtifactCore::PropertyType::Color: {
    const QColor a = lhs.value<QColor>();
    const QColor b = rhs.value<QColor>();
    if (!a.isValid() || !b.isValid()) {
      return false;
    }
    return std::abs(a.redF() - b.redF()) <= 0.001f &&
           std::abs(a.greenF() - b.greenF()) <= 0.001f &&
           std::abs(a.blueF() - b.blueF()) <= 0.001f &&
           std::abs(a.alphaF() - b.alphaF()) <= 0.001f;
  }
  default:
    return lhs == rhs;
  }
}

bool cleanNearDuplicateKeyframesForProperty(
    const ArtifactCore::AbstractPropertyPtr &property,
    int *outRemovedCount) {
  if (!property) {
    return false;
  }

  const auto keyframes = property->getKeyFrames();
  if (keyframes.size() < 3) {
    return false;
  }

  QVector<ArtifactCore::KeyFrame> cleaned;
  cleaned.reserve(keyframes.size());
  cleaned.push_back(keyframes.front());

  int removedCount = 0;
  const auto propertyType = property->getType();
  for (int i = 1; i + 1 < keyframes.size(); ++i) {
    const auto &previous = cleaned.back();
    const auto &current = keyframes[i];
    const auto &next = keyframes[i + 1];
    const QVariant previousValue =
        effectiveKeyframeValue(property.get(), previous);
    const QVariant currentValue =
        effectiveKeyframeValue(property.get(), current);
    const QVariant nextValue = effectiveKeyframeValue(property.get(), next);

    if (approximatelyEqualValue(previousValue, currentValue, propertyType) &&
        approximatelyEqualValue(currentValue, nextValue, propertyType)) {
      ++removedCount;
      continue;
    }

    cleaned.push_back(current);
  }

  cleaned.push_back(keyframes.back());
  if (removedCount == 0) {
    return false;
  }

  property->clearKeyFrames();
  for (const auto &keyframe : cleaned) {
    property->addKeyFrame(keyframe.time,
                          keyframe.value.isValid() ? keyframe.value
                                                   : property->getValue(),
                          keyframe.interpolation, keyframe.cp1_x,
                          keyframe.cp1_y, keyframe.cp2_x, keyframe.cp2_y,
                          keyframe.roving);
    property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
    property->setKeyFrameColorLabelAt(keyframe.time, keyframe.colorLabel);
    property->setKeyFrameSoftAt(keyframe.time, keyframe.soft);
  }

  if (outRemovedCount) {
    *outRemovedCount += removedCount;
  }
  return true;
}

bool cleanNearDuplicateKeyframes(
    const ArtifactCompositionPtr &composition,
    const QVector<KeyframePropertyRef> &refs,
    int *outRemovedCount) {
  if (!composition || refs.isEmpty()) {
    return false;
  }

  if (outRemovedCount) {
    *outRemovedCount = 0;
  }

  QSet<QString> changedLayers;
  bool changed = false;
  QSet<QString> seen;
  for (const auto &ref : refs) {
    const QString key =
        QStringLiteral("%1|%2").arg(ref.layerId.toString(), ref.propertyPath);
    if (seen.contains(key)) {
      continue;
    }
    seen.insert(key);

    const auto layer = composition->layerById(ref.layerId);
    if (!layer) {
      continue;
    }
    const auto property = findLayerPropertyByPath(layer, ref.propertyPath);
    if (!property || !property->isAnimatable()) {
      continue;
    }

    int removedCount = 0;
    if (!cleanNearDuplicateKeyframesForProperty(property, &removedCount)) {
      continue;
    }

    if (ref.propertyPath.startsWith(QStringLiteral("deformation2D."))) {
      layer->syncDeformation2DControlProperty(ref.propertyPath);
    }
    layer->changed();
    changedLayers.insert(layer->id().toString());
    changed = true;
    if (outRemovedCount) {
      *outRemovedCount += removedCount;
    }
  }

  for (const auto &layerId : changedLayers) {
    if (const auto layer = composition->layerById(LayerID(layerId))) {
      ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
          LayerChangedEvent{composition->id().toString(), layer->id().toString(),
                            LayerChangedEvent::ChangeType::Modified});
    }
  }

  return changed;
}

bool applyEvenKeyframeDistribution(
    const ArtifactCompositionPtr &composition,
    QVector<SelectedKeyframeRecord> *records,
    QSet<QString> *outSelectionKeys,
    int *outMovedCount) {
  if (!composition || !records || records->isEmpty()) {
    return false;
  }

  if (outSelectionKeys) {
    outSelectionKeys->clear();
  }
  if (outMovedCount) {
    *outMovedCount = 0;
  }

  std::map<QString, QVector<int>> groupedIndices;
  for (int i = 0; i < records->size(); ++i) {
    groupedIndices[selectedKeyframeRecordGroupKey(records->at(i))].push_back(i);
  }

  const int fpsScale = timelineFrameRateScale(composition);
  QSet<QString> changedLayers;
  bool changed = false;

  for (auto &entry : groupedIndices) {
    auto &indices = entry.second;
    if (indices.size() < 2) {
      continue;
    }

    std::sort(indices.begin(), indices.end(),
              [&](const int lhs, const int rhs) {
                return records->at(lhs).originalFrame <
                       records->at(rhs).originalFrame;
              });

    const auto firstFrame = records->at(indices.front()).originalFrame;
    const auto lastFrame = records->at(indices.back()).originalFrame;
    const qint64 span = std::max<qint64>(0, lastFrame - firstFrame);
    for (int i = 0; i < indices.size(); ++i) {
      const qint64 targetFrame =
          (indices.size() == 1)
              ? firstFrame
              : firstFrame +
                    (span * static_cast<qint64>(i)) /
                        static_cast<qint64>(indices.size() - 1);
      (*records)[indices[i]].targetFrame = targetFrame;
    }
  }

  std::map<QString, QVector<SelectedKeyframeRecord>> groupedRecords;
  for (const auto &record : *records) {
    groupedRecords[selectedKeyframeRecordGroupKey(record)].push_back(record);
  }

  for (auto &entry : groupedRecords) {
    auto &groupRecords = entry.second;
    if (groupRecords.isEmpty()) {
      continue;
    }

    std::sort(groupRecords.begin(), groupRecords.end(),
              [](const SelectedKeyframeRecord &lhs,
                 const SelectedKeyframeRecord &rhs) {
                return lhs.originalFrame < rhs.originalFrame;
              });

    const auto layer = composition->layerById(groupRecords.front().layerId);
    if (!layer) {
      continue;
    }
    const auto property =
        findLayerPropertyByPath(layer, groupRecords.front().propertyPath);
    if (!property || !property->isAnimatable()) {
      continue;
    }

    const auto existingKeyframes = property->getKeyFrames();
    QSet<qint64> selectedOriginalFrames;
    for (const auto &record : groupRecords) {
      selectedOriginalFrames.insert(record.originalFrame);
    }

    QVector<ArtifactCore::KeyFrame> combined;
    combined.reserve(existingKeyframes.size());
    for (const auto &keyframe : existingKeyframes) {
      const qint64 oldFrame = keyframe.time.rescaledTo(fpsScale);
      if (selectedOriginalFrames.contains(oldFrame)) {
        continue;
      }
      combined.push_back(keyframe);
    }

    for (const auto &record : groupRecords) {
      ArtifactCore::KeyFrame keyframe;
      keyframe.time = RationalTime(record.targetFrame, fpsScale);
      keyframe.value = record.value.isValid() ? record.value : property->getValue();
      keyframe.interpolation = record.interpolation;
      keyframe.colorLabel = record.colorLabel;
      keyframe.soft = record.soft;
      keyframe.anchor = record.anchor;
      keyframe.cp1_x = record.cp1_x;
      keyframe.cp1_y = record.cp1_y;
      keyframe.cp2_x = record.cp2_x;
      keyframe.cp2_y = record.cp2_y;
      keyframe.roving = record.roving;
      combined.push_back(keyframe);
      if (outSelectionKeys) {
        outSelectionKeys->insert(keyframeSelectionKey(
            record.layerId, record.propertyPath, record.targetFrame));
      }
    }

    std::sort(combined.begin(), combined.end(),
              [fpsScale](const ArtifactCore::KeyFrame &lhs,
                         const ArtifactCore::KeyFrame &rhs) {
                const qint64 lhsFrame = lhs.time.rescaledTo(fpsScale);
                const qint64 rhsFrame = rhs.time.rescaledTo(fpsScale);
                if (lhsFrame != rhsFrame) {
                  return lhsFrame < rhsFrame;
                }
                return lhs.interpolation < rhs.interpolation;
              });

    property->clearKeyFrames();
    for (const auto &keyframe : combined) {
      property->addKeyFrame(
          keyframe.time,
          keyframe.value.isValid() ? keyframe.value : property->getValue(),
          keyframe.interpolation, keyframe.cp1_x, keyframe.cp1_y,
          keyframe.cp2_x, keyframe.cp2_y, keyframe.roving);
      property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
      property->setKeyFrameColorLabelAt(keyframe.time, keyframe.colorLabel);
      property->setKeyFrameSoftAt(keyframe.time, keyframe.soft);
    }

    layer->changed();
    changedLayers.insert(layer->id().toString());
    changed = true;
  }

  for (const auto &layerId : changedLayers) {
    if (const auto layer = composition->layerById(LayerID(layerId))) {
      ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
          LayerChangedEvent{composition->id().toString(), layer->id().toString(),
                            LayerChangedEvent::ChangeType::Modified});
    }
  }

  if (outMovedCount) {
    *outMovedCount = static_cast<int>(outSelectionKeys ? outSelectionKeys->size()
                                                      : records->size());
  }

  return changed;
}

bool repeatSelectedKeyframeRecords(
    const ArtifactCompositionPtr &composition,
    const QVector<SelectedKeyframeRecord> &records,
    const qint64 baseFrame,
    const int repeatCount,
    QSet<QString> *outSelectionKeys,
    int *outMergedExistingKeyframeCount) {
  if (!composition || records.isEmpty() || repeatCount <= 0) {
    return false;
  }

  if (outSelectionKeys) {
    outSelectionKeys->clear();
  }
  if (outMergedExistingKeyframeCount) {
    *outMergedExistingKeyframeCount = 0;
  }

  std::map<QString, QVector<SelectedKeyframeRecord>> groupedRecords;
  for (const auto &record : records) {
    groupedRecords[selectedKeyframeRecordGroupKey(record)].push_back(record);
  }

  const int fpsScale = timelineFrameRateScale(composition);
  QSet<QString> changedLayers;
  bool changed = false;

  for (auto &entry : groupedRecords) {
    auto &groupRecords = entry.second;
    if (groupRecords.isEmpty()) {
      continue;
    }

    std::sort(groupRecords.begin(), groupRecords.end(),
              [](const SelectedKeyframeRecord &lhs,
                 const SelectedKeyframeRecord &rhs) {
                return lhs.originalFrame < rhs.originalFrame;
              });

    const auto layer = composition->layerById(groupRecords.front().layerId);
    if (!layer) {
      continue;
    }
    const auto property =
        findLayerPropertyByPath(layer, groupRecords.front().propertyPath);
    if (!property || !property->isAnimatable()) {
      continue;
    }

    const qint64 firstFrame = groupRecords.front().originalFrame;
    const qint64 lastFrame = groupRecords.back().originalFrame;
    const qint64 cycleSpan = std::max<qint64>(1, lastFrame - firstFrame + 1);

    for (int repeatIndex = 0; repeatIndex < repeatCount; ++repeatIndex) {
      const qint64 repeatBase =
          baseFrame + static_cast<qint64>(repeatIndex) * cycleSpan;
      for (const auto &record : groupRecords) {
        const qint64 newFrame = repeatBase + (record.originalFrame - firstFrame);
        ArtifactCore::KeyFrame keyframe;
        keyframe.time = RationalTime(newFrame, fpsScale);
        keyframe.value = record.value.isValid() ? record.value : property->getValue();
        keyframe.interpolation = record.interpolation;
        keyframe.colorLabel = record.colorLabel;
        keyframe.soft = record.soft;
        keyframe.anchor = record.anchor;
        keyframe.cp1_x = record.cp1_x;
        keyframe.cp1_y = record.cp1_y;
        keyframe.cp2_x = record.cp2_x;
        keyframe.cp2_y = record.cp2_y;
        keyframe.roving = record.roving;
        if (property->hasKeyFrameAt(keyframe.time)) {
          if (outMergedExistingKeyframeCount) {
            ++(*outMergedExistingKeyframeCount);
          }
        }
        property->addKeyFrame(keyframe.time, keyframe.value, keyframe.interpolation,
                              keyframe.cp1_x, keyframe.cp1_y, keyframe.cp2_x,
                              keyframe.cp2_y, keyframe.roving);
        property->setKeyFrameColorLabelAt(keyframe.time, keyframe.colorLabel);
        property->setKeyFrameSoftAt(keyframe.time, keyframe.soft);
        property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
        if (outSelectionKeys) {
          outSelectionKeys->insert(keyframeSelectionKey(
              record.layerId, record.propertyPath, newFrame));
        }
      }
    }

    layer->changed();
    changedLayers.insert(layer->id().toString());
    changed = true;
  }

  for (const auto &layerId : changedLayers) {
    if (const auto layer = composition->layerById(LayerID(layerId))) {
      ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
          LayerChangedEvent{composition->id().toString(), layer->id().toString(),
                            LayerChangedEvent::ChangeType::Modified});
    }
  }

  return changed;
}

enum class KeyframeRangeTransformKind {
  Stretch,
  Reverse,
  Mirror,
  Normalize,
  ScaleValues,
  OffsetValues
};

struct KeyframeRangeTransformOptions {
  KeyframeRangeTransformKind kind = KeyframeRangeTransformKind::Stretch;
  qint64 targetDuration = 0;
  qint64 targetStartFrame = 0;
  double scale = 1.0;
  double valueScale = 1.0;
  double valueOffset = 0.0;
  bool useTargetStartFrame = false;
  bool reverseOrder = false;
  int randomJitter = 0;
};

QVariant transformKeyframeValue(const ArtifactCore::AbstractProperty *property,
                                const QVariant &value,
                                const KeyframeRangeTransformOptions &options) {
  if (!value.isValid() || !property) {
    return value;
  }

  switch (property->getType()) {
  case ArtifactCore::PropertyType::Float:
  case ArtifactCore::PropertyType::Integer: {
    const double base = value.toDouble();
    const double transformed =
        options.kind == KeyframeRangeTransformKind::ScaleValues
            ? base * options.valueScale
            : base + options.valueOffset;
    return property->getType() == ArtifactCore::PropertyType::Integer
               ? QVariant(static_cast<int>(std::llround(transformed)))
               : QVariant(transformed);
  }
  case ArtifactCore::PropertyType::Boolean:
    return value;
  case ArtifactCore::PropertyType::Color:
    return value;
  default:
    return value;
  }
}

bool applySelectedKeyframeRangeTransform(
    const ArtifactCompositionPtr &composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const KeyframeRangeTransformOptions &options,
    QSet<QString> *outSelectionKeys,
    int *outAffectedCount) {
  if (!composition || markers.isEmpty()) {
    return false;
  }

  if (outSelectionKeys) {
    outSelectionKeys->clear();
  }
  if (outAffectedCount) {
    *outAffectedCount = 0;
  }

  auto records = collectSelectedKeyframeRecords(composition, markers);
  if (records.isEmpty()) {
    return false;
  }

  std::map<QString, QVector<SelectedKeyframeRecord>> groupedRecords;
  for (const auto &record : records) {
    groupedRecords[selectedKeyframeRecordGroupKey(record)].push_back(record);
  }

  const int fpsScale = timelineFrameRateScale(composition);
  QSet<QString> changedLayers;
  bool changed = false;
  int affected = 0;

  for (auto &entry : groupedRecords) {
    auto &groupRecords = entry.second;
    if (groupRecords.isEmpty()) {
      continue;
    }

    std::sort(groupRecords.begin(), groupRecords.end(),
              [](const SelectedKeyframeRecord &lhs,
                 const SelectedKeyframeRecord &rhs) {
                return lhs.originalFrame < rhs.originalFrame;
              });

    const auto layer = composition->layerById(groupRecords.front().layerId);
    if (!layer) {
      continue;
    }
    const auto property =
        findLayerPropertyByPath(layer, groupRecords.front().propertyPath);
    if (!property || !property->isAnimatable()) {
      continue;
    }

    const qint64 firstFrame = groupRecords.front().originalFrame;
    const qint64 lastFrame = groupRecords.back().originalFrame;
    const qint64 span = std::max<qint64>(1, lastFrame - firstFrame);
    const qint64 targetDuration =
        options.kind == KeyframeRangeTransformKind::Normalize
            ? std::max<qint64>(1, options.targetDuration)
            : span;
    QVector<ArtifactCore::KeyFrame> transformed;
    transformed.reserve(groupRecords.size());

    for (int i = 0; i < groupRecords.size(); ++i) {
      const auto &record = groupRecords[i];
      qint64 newFrame = record.originalFrame;
      switch (options.kind) {
      case KeyframeRangeTransformKind::Stretch: {
        const double normalized = static_cast<double>(record.originalFrame - firstFrame) /
                                  static_cast<double>(std::max<qint64>(1, span));
        newFrame = firstFrame + static_cast<qint64>(std::llround(normalized * span * options.scale));
        break;
      }
      case KeyframeRangeTransformKind::Reverse:
        newFrame = firstFrame + (lastFrame - record.originalFrame);
        break;
      case KeyframeRangeTransformKind::Mirror: {
        const qint64 center = firstFrame + span / 2;
        newFrame = center - (record.originalFrame - center);
        break;
      }
      case KeyframeRangeTransformKind::Normalize: {
        const double ratio = groupRecords.size() == 1
                                 ? 0.0
                                 : static_cast<double>(i) /
                                       static_cast<double>(groupRecords.size() - 1);
        newFrame = firstFrame + static_cast<qint64>(std::llround(ratio * targetDuration));
        break;
      }
      case KeyframeRangeTransformKind::ScaleValues:
      case KeyframeRangeTransformKind::OffsetValues:
        break;
      }

      if (options.useTargetStartFrame &&
          options.kind != KeyframeRangeTransformKind::ScaleValues &&
          options.kind != KeyframeRangeTransformKind::OffsetValues) {
        newFrame += options.targetStartFrame - firstFrame;
      }

      ArtifactCore::KeyFrame keyframe;
      keyframe.time = RationalTime(newFrame, fpsScale);
      keyframe.value = transformKeyframeValue(
          property.get(), record.value.isValid() ? record.value : property->getValue(),
          options);
      keyframe.interpolation = record.interpolation;
      keyframe.colorLabel = record.colorLabel;
      keyframe.soft = record.soft;
      keyframe.anchor = record.anchor;
      keyframe.cp1_x = record.cp1_x;
      keyframe.cp1_y = record.cp1_y;
      keyframe.cp2_x = record.cp2_x;
      keyframe.cp2_y = record.cp2_y;
      keyframe.roving = record.roving;
      transformed.push_back(keyframe);
    }

    property->clearKeyFrames();
    for (const auto &keyframe : transformed) {
      property->addKeyFrame(keyframe.time,
                            keyframe.value.isValid() ? keyframe.value
                                                     : property->getValue(),
                            keyframe.interpolation, keyframe.cp1_x,
                            keyframe.cp1_y, keyframe.cp2_x, keyframe.cp2_y,
                            keyframe.roving);
      property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
      property->setKeyFrameColorLabelAt(keyframe.time, keyframe.colorLabel);
      property->setKeyFrameSoftAt(keyframe.time, keyframe.soft);
      if (outSelectionKeys) {
        outSelectionKeys->insert(keyframeSelectionKey(
            groupRecords.front().layerId, groupRecords.front().propertyPath,
            keyframe.time.rescaledTo(fpsScale)));
      }
    }
    layer->changed();
    changedLayers.insert(layer->id().toString());
    changed = true;
    affected += transformed.size();
  }

  for (const auto &layerId : changedLayers) {
    if (const auto layer = composition->layerById(LayerID(layerId))) {
      ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
          LayerChangedEvent{composition->id().toString(), layer->id().toString(),
                            LayerChangedEvent::ChangeType::Modified});
    }
  }

  if (outAffectedCount) {
    *outAffectedCount = affected;
  }
  return changed;
}

int applyInterpolationToSelectedKeyframesImpl(
    const ArtifactCompositionPtr &composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const ArtifactCore::InterpolationType interpolationType) {
  if (!composition || markers.isEmpty()) {
    return 0;
  }

  QSet<QString> seen;
  QVector<InterpolationChangeRecord> records;

  for (const auto &marker : markers) {
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    const QString dedupeKey =
        QStringLiteral("%1|%2|%3").arg(marker.layerId.toString(), marker.propertyPath,
                                        QString::number(frame));
    if (seen.contains(dedupeKey)) {
      continue;
    }
    seen.insert(dedupeKey);

    const auto layer = composition->layerById(marker.layerId);
    if (!layer) {
      continue;
    }
    const auto property = findLayerPropertyByPath(layer, marker.propertyPath);
    if (!property || !property->isAnimatable()) {
      continue;
    }

    const RationalTime time(frame, timelineFrameRateScale(composition));
    const auto keyframes = property->getKeyFrames();
    const auto it = std::find_if(keyframes.cbegin(), keyframes.cend(),
                                 [&time](const ArtifactCore::KeyFrame &keyframe) {
                                   return keyframe.time == time;
                                 });
    if (it == keyframes.cend()) {
      continue;
    }

    const ArtifactCore::KeyFrame before = *it;
    ArtifactCore::KeyFrame after = before;
    after.interpolation = interpolationType;
    const bool wasBezier = before.interpolation == ArtifactCore::InterpolationType::Bezier;
    if (interpolationType == ArtifactCore::InterpolationType::Bezier && !wasBezier) {
      after.cp1_x = 0.42f;
      after.cp1_y = 0.0f;
      after.cp2_x = 0.58f;
      after.cp2_y = 1.0f;
    } else if (interpolationType == ArtifactCore::InterpolationType::EaseIn
               || interpolationType == ArtifactCore::InterpolationType::EaseOut
               || interpolationType == ArtifactCore::InterpolationType::EaseInOut) {
      // AE Easy Ease: velocity に基づき Bezier ハンドルを自動算出する。
      after.interpolation = ArtifactCore::InterpolationType::Bezier;
      float cp1x = 0.42f, cp1y = 0.0f, cp2x = 0.58f, cp2y = 1.0f;
      const bool easeIn = interpolationType == ArtifactCore::InterpolationType::EaseIn
                          || interpolationType == ArtifactCore::InterpolationType::EaseInOut;
      const bool easeOut = interpolationType == ArtifactCore::InterpolationType::EaseOut
                           || interpolationType == ArtifactCore::InterpolationType::EaseInOut;
      if (tryComputeEasyEaseHandles(keyframes, before, easeIn, easeOut, cp1x, cp1y, cp2x, cp2y)) {
        after.cp1_x = cp1x;
        after.cp1_y = cp1y;
        after.cp2_x = cp2x;
        after.cp2_y = cp2y;
      } else {
        after.cp1_x = 0.42f;
        after.cp1_y = 0.0f;
        after.cp2_x = 0.58f;
        after.cp2_y = 1.0f;
      }
    }
    records.push_back(InterpolationChangeRecord{
        layer,
        marker.propertyPath,
        time,
        before,
        after,
    });
  }

  if (records.isEmpty()) {
    return 0;
  }

  const int appliedCount = static_cast<int>(records.size());
  if (auto *mgr = UndoManager::instance()) {
    return mgr->push(std::make_unique<ApplyInterpolationCommand>(std::move(records)))
               ? appliedCount
               : 0;
  }
  return 0;
}

int applyRovingToSelectedKeyframesImpl(
    const ArtifactCompositionPtr &composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const bool roving) {
  if (!composition || markers.isEmpty()) {
    return 0;
  }

  QSet<QString> seen;
  QVector<RovingChangeRecord> records;

  for (const auto &marker : markers) {
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    const QString dedupeKey =
        QStringLiteral("%1|%2|%3").arg(marker.layerId.toString(), marker.propertyPath,
                                        QString::number(frame));
    if (seen.contains(dedupeKey)) {
      continue;
    }
    seen.insert(dedupeKey);

    const auto layer = composition->layerById(marker.layerId);
    if (!layer) {
      continue;
    }
    const auto property = findLayerPropertyByPath(layer, marker.propertyPath);
    if (!property || !property->isAnimatable()) {
      continue;
    }

    const RationalTime time(frame, timelineFrameRateScale(composition));
    const auto keyframes = property->getKeyFrames();
    const auto it = std::find_if(keyframes.cbegin(), keyframes.cend(),
                                 [&time](const ArtifactCore::KeyFrame &keyframe) {
                                   return keyframe.time == time;
                                 });
    if (it == keyframes.cend()) {
      continue;
    }

    const ArtifactCore::KeyFrame before = *it;
    ArtifactCore::KeyFrame after = before;
    after.roving = roving;
    records.push_back(RovingChangeRecord{
        layer,
        marker.propertyPath,
        time,
        before,
        after,
    });
  }

  if (records.isEmpty()) {
    return 0;
  }

  const int appliedCount = static_cast<int>(records.size());
  if (auto *mgr = UndoManager::instance()) {
    return mgr->push(std::make_unique<ApplyRovingCommand>(std::move(records)))
               ? appliedCount
               : 0;
  }
  return 0;
}

bool sameTimelineRowDescriptor(const TimelineRowDescriptor &lhs,
                               const TimelineRowDescriptor &rhs) {
  return lhs.layerId == rhs.layerId && lhs.kind == rhs.kind &&
         lhs.label == rhs.label && lhs.propertyPath == rhs.propertyPath &&
         lhs.auxiliaryText == rhs.auxiliaryText &&
         lhs.auxiliaryTone == rhs.auxiliaryTone &&
         lhs.stateText == rhs.stateText &&
         lhs.stateTone == rhs.stateTone;
}

template <typename T>
bool sameVisualList(const QVector<T> &lhs, const QVector<T> &rhs,
                    bool (*equals)(const T &, const T &)) {
  if (lhs.size() != rhs.size()) {
    return false;
  }
  for (int i = 0; i < lhs.size(); ++i) {
    if (!equals(lhs[i], rhs[i])) {
      return false;
    }
  }
  return true;
}

QString formatClipTooltip(
    const ArtifactTimelineTrackPainterView::TrackClipVisual &clip) {
  const QString title = clip.title.isEmpty() ? clip.clipId : clip.title;
  const QString kindText = [&]() {
    switch (clip.kind) {
    case ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::GroupContainer:
      return tt("timeline.kind_group_container", "Kind: Group Container");
    case ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Transition:
      return tt("timeline.kind_transition", "Kind: Transition");
    case ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Audio:
      return tt("timeline.kind_audio", "Kind: Audio");
    case ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Video:
      return tt("timeline.kind_video", "Kind: Video");
    case ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Generic:
    default:
      return tt("timeline.kind_generic", "Kind: Generic");
    }
  }();
  const QString startText = tt("timeline.start_frame", "Start: F%1")
                                .arg(QString::number(clip.startFrame, 'f', 1));
  const QString endText =
      tt("timeline.end_frame", "End: F%1")
          .arg(QString::number(clip.startFrame + clip.durationFrame, 'f', 1));
  const QString durationText =
      tt("timeline.duration_frames", "Duration: %1 frames")
          .arg(QString::number(clip.durationFrame, 'f', 1));
  const QString stateText = clip.selected ? tt("timeline.state_selected", "State: Selected")
                                          : tt("timeline.state_idle", "State: Idle");
  const QString sourceText = [&]() {
    switch (clip.sourceState) {
    case ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Missing: return tt("timeline.source_missing", "Source: Missing");
    case ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Proxy: return tt("timeline.source_proxy", "Source: Proxy");
    case ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Unreadable: return tt("timeline.source_unreadable", "Source: Unreadable");
    case ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::SequenceGap: return tt("timeline.source_sequence_gap", "Source: Sequence Gap");
    case ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Ready: default: return tt("timeline.source_ready", "Source: Ready");
    }
  }();
  QStringList lines;
  lines << title << startText << endText << durationText << stateText << sourceText << kindText;
  if (clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Audio &&
      (clip.audioFadeInFrames > 0.0 || clip.audioFadeOutFrames > 0.0)) {
    lines << tt("timeline.audio_fade", "Audio fade: in %1f · out %2f")
                 .arg(QString::number(clip.audioFadeInFrames, 'f', 1),
                      QString::number(clip.audioFadeOutFrames, 'f', 1));
  }
  if ((clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Audio ||
       clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Video) &&
      clip.audioMuted) {
    lines << tt("timeline.audio_muted", "Audio: Muted");
  }
  if (!clip.waveformPeaks.isEmpty()) {
    lines << waveformPreviewSummary(clip.waveformPeaks, clip.waveformRms);
  } else if (clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Audio) {
    lines << waveformPreviewSummary(clip.waveformPeaks, clip.waveformRms);
  }
  return lines.join(QStringLiteral("\n"));
}

bool markerAtCurrentFrame(
    const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &marker,
    const double currentFrame);

QString keyframeAnchorLabel(ArtifactCore::KeyFrame::Anchor anchor);
QString keyframeInterpolationLabel(ArtifactCore::InterpolationType type);

QString formatMarkerTooltip(
    const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &marker,
    const double currentFrame, const bool hovered, const bool nearestToCurrent) {
  const QString label =
      marker.label.isEmpty()
          ? ArtifactTimelineKeyframeModel::displayLabelForPropertyPath(
                marker.propertyPath)
          : marker.label;
  const QString frameText =
      tt("timeline.frame", "Frame: F%1").arg(QString::number(marker.frame, 'f', 1));
  const QString pathText = tt("timeline.path", "Path: %1").arg(marker.propertyPath);
  const QString laneText = marker.laneCount > 1 ? tt("timeline.lane_with_count", "Lane: %1/%2")
                                                      .arg(marker.laneIndex + 1)
                                                      .arg(marker.laneCount)
                                                : tt("timeline.lane_single", "Lane: 1/1");
  const QString easingText = tt("timeline.incoming_outgoing", "Incoming: %1 | Outgoing: %2")
                                 .arg(marker.incomingEased ? tt("timeline.eased", "eased")
                                                           : tt("timeline.linear_word", "linear"))
                                 .arg(marker.outgoingEased ? tt("timeline.eased", "eased")
                                                           : tt("timeline.linear_word", "linear"));
  const QString interpolationText =
      tt("timeline.interpolation_value", "Interpolation: %1")
          .arg(keyframeInterpolationLabel(marker.interpolation));
  const QString anchorText =
      tt("timeline.anchor_value", "Anchor: %1").arg(keyframeAnchorLabel(marker.anchor));
  const QString rovingText =
      marker.roving ? tt("timeline.roving_on", "Roving: On")
                    : tt("timeline.roving_off", "Roving: Off");
  const QString colorText = marker.labelColor.isValid()
                                ? tt("timeline.label_value", "Label: %1").arg(marker.labelColor.name())
                                : tt("timeline.label_none", "Label: None");
  const QString selectionText =
      marker.selected
          ? tt("timeline.selection_keyframe", "Selection: Selected keyframe")
          : (marker.selectedLayer ? tt("timeline.selection_layer", "Selection: Selected layer")
                                  : tt("timeline.selection_idle", "Selection: Idle"));
  const QString relationText =
      markerAtCurrentFrame(marker, currentFrame)
          ? tt("timeline.relation_current", "Relation: At current frame")
          : (nearestToCurrent ? tt("timeline.relation_nearest", "Relation: Nearest to current")
                              : tt("timeline.relation_off_current", "Relation: Off current"));
  const QString hoverText =
      hovered ? tt("timeline.state_hovered", "State: Hovered")
              : tt("timeline.state_visible", "State: Visible");
  const QString valueText = marker.value.isValid()
      ? tt("timeline.keyframe_value", "Value: %1")
            .arg(formatTimelinePropertyValue(marker.propertyPath, marker.value))
      : tt("timeline.value_none", "Value: N/A");
  QString tooltip = label + QStringLiteral("\n") + frameText + QStringLiteral("\n") +
         valueText + QStringLiteral("\n") +
         pathText + QStringLiteral("\n") + laneText + QStringLiteral("\n") +
         easingText + QStringLiteral("\n") + interpolationText +
         QStringLiteral("\n") + anchorText + QStringLiteral("\n") +
         rovingText + QStringLiteral("\n") + colorText + QStringLiteral("\n") +
         selectionText +
         QStringLiteral("\n") + relationText + QStringLiteral("\n") +
         hoverText;
  if (marker.soft) {
    tooltip += QStringLiteral("\n") + tt("timeline.soft_key_state", "Soft key: Pending confirmation");
  }
  if (marker.selected) {
    tooltip += QStringLiteral("\n") +
        tt("timeline.shortcuts_keyframe",
           "Shortcuts: Delete/Backspace remove, Ctrl+D duplicate, Left/Right move, Shift+Left/Right move 10f, Shift+Drag=time lock, Ctrl+Drag=value lock, O=proportional, [ ]=radius");
  }
  if (marker.bezier || marker.incomingBezier || marker.outgoingBezier) {
    tooltip += QStringLiteral("\n") +
        tt("timeline.bezier_active", "Bezier handles available in Mini or Curve Editor");
  }
  return tooltip;
}

QString formatKeyframeDragTooltip(const int selectionCount, const double deltaFrames,
                                  const double targetFrame,
                                  const QString &snapLabel,
                                  const bool proportionalEditing = false,
                                  const double proportionalRadius = 0.0) {
  const QString countText =
      selectionCount == 1 ? tt("timeline.one_keyframe", "1 keyframe")
                          : tt("timeline.many_keyframes", "%1 keyframes").arg(selectionCount);
  QString tooltip = tt("timeline.moving_keyframes", "Moving %1\nDelta: %2 frames\nTarget: F%3")
      .arg(countText)
      .arg(QString::number(deltaFrames, 'f', 1))
      .arg(QString::number(targetFrame, 'f', 1));
  if (proportionalEditing && selectionCount > 1) {
    tooltip += QStringLiteral("\n") +
        tt("timeline.proportional_editing", "Proportional: radius %1f")
            .arg(QString::number(proportionalRadius, 'f', 1));
  }
  if (!snapLabel.isEmpty()) {
    tooltip += QStringLiteral("\n") + tt("timeline.snap_label", "Snap: %1").arg(snapLabel);
  }
  return tooltip;
}

constexpr double kMinTimelineProportionalRadius = 1.0;
constexpr double kMaxTimelineProportionalRadius = 240.0;

double proportionalTimelineWeight(const double distance, const double radius) {
  if (radius <= 0.0) {
    return distance <= 0.0 ? 1.0 : 0.0;
  }
  if (distance >= radius) {
    return 0.0;
  }
  const double t = std::clamp(1.0 - (distance / radius), 0.0, 1.0);
  return t * t * (3.0 - 2.0 * t);
}

double proportionalTimelineDelta(const double originalFrame,
                                 const double pivotFrame,
                                 const double pivotDeltaFrames,
                                 const bool proportionalEditing,
                                 const double proportionalRadius,
                                 const int selectionCount) {
  if (!proportionalEditing || selectionCount <= 1) {
    return pivotDeltaFrames;
  }
  return pivotDeltaFrames *
         proportionalTimelineWeight(std::abs(originalFrame - pivotFrame),
                                    proportionalRadius);
}

double proportionalTimelineScaledFrame(const double originalFrame,
                                       const double draggedEdgeOriginalFrame,
                                       const double pivotFrame,
                                       const double targetDraggedEdgeFrame,
                                       const bool proportionalEditing,
                                       const double proportionalRadius,
                                       const int selectionCount) {
  const double originalSpan = draggedEdgeOriginalFrame - pivotFrame;
  if (!proportionalEditing || selectionCount <= 2 ||
      std::abs(originalSpan) < 0.0001) {
    const double targetSpan = targetDraggedEdgeFrame - pivotFrame;
    const double scale = targetSpan / originalSpan;
    return pivotFrame + (originalFrame - pivotFrame) * scale;
  }
  const double targetSpan = targetDraggedEdgeFrame - pivotFrame;
  const double globalScale = targetSpan / originalSpan;
  const double weight = proportionalTimelineWeight(
      std::abs(originalFrame - draggedEdgeOriginalFrame),
      proportionalRadius);
  const double weightedScale = 1.0 + (globalScale - 1.0) * weight;
  return pivotFrame + (originalFrame - pivotFrame) * weightedScale;
}

void drawTimelineProportionalGuide(
    QPainter &p, const QRect &dirtyRect, const TimelineThemeColors &theme,
    const QVector<int> &trackHeights, const QVector<int> &trackTops,
    const QVector<int> &trackIndices, const double ppf, const double xOffset,
    const double yOffset, const double pivotFrame, const double radius) {
  if (radius <= 0.0 || trackIndices.isEmpty()) {
    return;
  }

  const qreal leftX = static_cast<qreal>((pivotFrame - radius) * ppf - xOffset);
  const qreal rightX = static_cast<qreal>((pivotFrame + radius) * ppf - xOffset);
  const qreal centerX = static_cast<qreal>(pivotFrame * ppf - xOffset);
  const qreal bandLeft = std::min(leftX, rightX);
  const qreal bandWidth = std::max<qreal>(1.0, std::abs(rightX - leftX));

  QColor fill = theme.accent;
  fill.setAlpha(18);
  QColor border = theme.accent.lighter(126);
  border.setAlpha(144);
  QColor center = theme.accent.lighter(150);
  center.setAlpha(200);

  for (const int trackIndex : trackIndices) {
    if (trackIndex < 0 || trackIndex >= trackHeights.size()) {
      continue;
    }
    const int trackTop = trackTopAt(trackTops, trackHeights, trackIndex);
    const int trackH = trackHeights[trackIndex];
    const qreal laneTop = static_cast<qreal>(trackTop + 3.0 - yOffset);
    const qreal laneBottom = static_cast<qreal>(trackTop + trackH - 3.0 - yOffset);
    const QRectF guideRect(bandLeft, laneTop, bandWidth, laneBottom - laneTop);
    if (!guideRect.intersects(QRectF(dirtyRect))) {
      continue;
    }

    p.fillRect(guideRect, fill);
    p.setPen(QPen(border, 1.0, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(leftX, laneTop), QPointF(leftX, laneBottom));
    p.drawLine(QPointF(rightX, laneTop), QPointF(rightX, laneBottom));
    p.setPen(QPen(center, 1.2, Qt::DashLine, Qt::RoundCap));
    p.drawLine(QPointF(centerX, laneTop), QPointF(centerX, laneBottom));
  }
}

QString formatKeyframeAreaTooltip(const KeyframeAreaVisual &area,
                                  const bool selected,
                                  const QString &modeText = QString()) {
  const QString label = ArtifactTimelineKeyframeModel::displayLabelForPropertyPath(
      area.propertyPath);
  const qint64 startFrame = static_cast<qint64>(std::llround(area.startFrame));
  const qint64 endFrame = static_cast<qint64>(std::llround(area.endFrame));
  const qint64 durationFrames = std::max<qint64>(1, endFrame - startFrame);
  QStringList lines;
  lines << (label.isEmpty() ? tt("timeline.keyframe_area", "Keyframe Area") : label);
  lines << tt("timeline.area_range", "Range: F%1 - F%2")
               .arg(startFrame)
               .arg(endFrame);
  lines << tt("timeline.area_duration", "Span: %1 frames").arg(durationFrames);
  if (area.value.isValid()) {
    lines << tt("timeline.area_value", "Value: %1")
                 .arg(formatTimelinePropertyValue(area.propertyPath, area.value));
  }
  lines << (selected ? tt("timeline.state_selected", "State: Selected")
                     : tt("timeline.state_idle", "State: Idle"));
  if (!modeText.isEmpty()) {
    lines << modeText;
  }
  return lines.join(QStringLiteral("\n"));
}

QString appendRamPreviewPriorityHint(const QString &tooltipText) {
  auto *playback = ArtifactPlaybackService::instance();
  if (!playback) {
    return tooltipText;
  }
  const auto currentFrame = playback->currentFrame().framePosition();
  const QString priorityReason = playback->ramPreviewPriorityReason(currentFrame);
  if (priorityReason.trimmed().isEmpty()) {
    return tooltipText;
  }
  const QString hint = QStringLiteral("RAM preview: %1").arg(priorityReason);
  return tooltipText.isEmpty() ? hint : tooltipText + QStringLiteral("\n") + hint;
}

QString formatKeyframeCollisionLabel(const int count) {
  return count == 1
             ? tt("timeline.collision_single", "collides with 1 existing keyframe")
             : tt("timeline.collision_many", "collides with %1 existing keyframes").arg(count);
}

QString formatKeyframeNoun(const int count) {
  return count == 1 ? tt("timeline.keyframe_singular", "keyframe") : tt("timeline.keyframe_plural", "keyframes");
}

bool triggerTimelineShortcut(QWidget *source, const int key,
                             const Qt::KeyboardModifiers modifiers) {
  if (!source || !source->parentWidget()) {
    return false;
  }

  QKeyEvent press(QEvent::KeyPress, key, modifiers);
  QCoreApplication::sendEvent(source->parentWidget(), &press);
  return press.isAccepted();
}

QString formatFrameUnit(const qint64 count) {
  return count == 1 ? tt("timeline.frame_singular", "frame") : tt("timeline.frame_plural", "frames");
}

QColor keyframeColorLabelColor(const ArtifactCore::KeyFrame::ColorLabel label) {
  switch (label) {
  case ArtifactCore::KeyFrame::ColorLabel::Red:
    return QColor(236, 87, 87);
  case ArtifactCore::KeyFrame::ColorLabel::Blue:
    return QColor(89, 159, 255);
  case ArtifactCore::KeyFrame::ColorLabel::Yellow:
    return QColor(246, 207, 73);
  case ArtifactCore::KeyFrame::ColorLabel::Green:
    return QColor(89, 196, 130);
  case ArtifactCore::KeyFrame::ColorLabel::Purple:
    return QColor(177, 121, 255);
  case ArtifactCore::KeyFrame::ColorLabel::Gray:
    return QColor(156, 164, 174);
  case ArtifactCore::KeyFrame::ColorLabel::None:
  default:
    return QColor();
  }
}

QColor keyframeInterpolationColor(const ArtifactCore::InterpolationType type,
                                  const bool selectedLayer) {
  // 補間種別ごとに gold を変化させ、1 画面内で「どのキーが hold でどのキーが
  // bezier か」を判別できるようにする。labelColor は別系統のため干渉しない。
  // base は従来値を保ったまま、種別ごとに輝度差だけを付ける。
  const QColor base = selectedLayer ? QColor(225, 195, 108) : QColor(198, 163, 75);
  int delta = 0;
  switch (type) {
  case ArtifactCore::InterpolationType::Constant:
    delta = -46;
    break;
  case ArtifactCore::InterpolationType::Bezier:
    delta = 24;
    break;
  case ArtifactCore::InterpolationType::EaseIn:
  case ArtifactCore::InterpolationType::EaseOut:
  case ArtifactCore::InterpolationType::EaseInOut:
    delta = -18;
    break;
  case ArtifactCore::InterpolationType::CatmullRom:
  case ArtifactCore::InterpolationType::Hermite:
    delta = 12;
    break;
  case ArtifactCore::InterpolationType::BounceIn:
  case ArtifactCore::InterpolationType::BounceOut:
  case ArtifactCore::InterpolationType::BounceInOut:
  case ArtifactCore::InterpolationType::ElasticIn:
  case ArtifactCore::InterpolationType::ElasticOut:
  case ArtifactCore::InterpolationType::ElasticInOut:
  case ArtifactCore::InterpolationType::BackIn:
  case ArtifactCore::InterpolationType::BackOut:
  case ArtifactCore::InterpolationType::BackInOut:
    delta = -32;
    break;
  default:
    delta = 0;
    break;
  }
  return base.lighter(100 + delta);
}

QString keyframeAnchorLabel(const ArtifactCore::KeyFrame::Anchor anchor) {
  switch (anchor) {
  case ArtifactCore::KeyFrame::Anchor::LockToIn:
    return tt("timeline.pinned_to_layer_time", "Pinned to Layer Time");
  case ArtifactCore::KeyFrame::Anchor::LockToOut:
    return tt("timeline.lock_to_out", "Lock to Out");
  case ArtifactCore::KeyFrame::Anchor::StretchWithLayer:
    return tt("timeline.stretch_with_layer", "Stretch with Layer");
  case ArtifactCore::KeyFrame::Anchor::Absolute:
  default:
    return tt("timeline.absolute", "Absolute");
  }
}

QString keyframeInterpolationLabel(const ArtifactCore::InterpolationType type) {
  switch (type) {
  case ArtifactCore::InterpolationType::Constant:
    return tt("timeline.hold", "Hold");
  case ArtifactCore::InterpolationType::EaseIn:
    return tt("timeline.ease_in", "Ease In");
  case ArtifactCore::InterpolationType::EaseOut:
    return tt("timeline.ease_out", "Ease Out");
  case ArtifactCore::InterpolationType::EaseInOut:
    return tt("timeline.ease_in_out", "Ease In/Out");
  case ArtifactCore::InterpolationType::Bezier:
    return tt("timeline.bezier", "Bezier");
  case ArtifactCore::InterpolationType::CatmullRom:
    return tt("timeline.catmull_rom", "Catmull-Rom");
  case ArtifactCore::InterpolationType::Hermite:
    return tt("timeline.hermite", "Hermite");
  case ArtifactCore::InterpolationType::BounceIn:
    return tt("timeline.bounce_in", "Bounce In");
  case ArtifactCore::InterpolationType::BounceOut:
    return tt("timeline.bounce_out", "Bounce Out");
  case ArtifactCore::InterpolationType::BounceInOut:
    return tt("timeline.bounce_in_out", "Bounce In/Out");
  case ArtifactCore::InterpolationType::ElasticIn:
    return tt("timeline.elastic_in", "Elastic In");
  case ArtifactCore::InterpolationType::ElasticOut:
    return tt("timeline.elastic_out", "Elastic Out");
  case ArtifactCore::InterpolationType::ElasticInOut:
    return tt("timeline.elastic_in_out", "Elastic In/Out");
  case ArtifactCore::InterpolationType::BackIn:
    return tt("timeline.back_in", "Back In");
  case ArtifactCore::InterpolationType::BackOut:
    return tt("timeline.back", "Back");
  case ArtifactCore::InterpolationType::BackInOut:
    return tt("timeline.back_in_out", "Back In/Out");
  case ArtifactCore::InterpolationType::Sine:
    return tt("timeline.sine", "Sine");
  case ArtifactCore::InterpolationType::Cubic:
    return tt("timeline.cubic", "Cubic");
  case ArtifactCore::InterpolationType::Exponential:
    return tt("timeline.exponential", "Exponential");
  case ArtifactCore::InterpolationType::CubicIn:
    return tt("timeline.cubic_in", "Cubic In");
  case ArtifactCore::InterpolationType::CubicInOut:
    return tt("timeline.cubic_in_out", "Cubic In/Out");
  case ArtifactCore::InterpolationType::QuarticIn:
    return tt("timeline.quartic_in", "Quartic In");
  case ArtifactCore::InterpolationType::QuarticInOut:
    return tt("timeline.quartic_in_out", "Quartic In/Out");
  case ArtifactCore::InterpolationType::QuinticIn:
    return tt("timeline.quintic_in", "Quintic In");
  case ArtifactCore::InterpolationType::QuinticInOut:
    return tt("timeline.quintic_in_out", "Quintic In/Out");
  case ArtifactCore::InterpolationType::SineIn:
    return tt("timeline.sine_in", "Sine In");
  case ArtifactCore::InterpolationType::SineInOut:
    return tt("timeline.sine_in_out", "Sine In/Out");
  case ArtifactCore::InterpolationType::CircularIn:
    return tt("timeline.circular_in", "Circular In");
  case ArtifactCore::InterpolationType::CircularInOut:
    return tt("timeline.circular_in_out", "Circular In/Out");
  case ArtifactCore::InterpolationType::ExponentialIn:
    return tt("timeline.exponential_in", "Exponential In");
  case ArtifactCore::InterpolationType::ExponentialInOut:
    return tt("timeline.exponential_in_out", "Exponential In/Out");
  case ArtifactCore::InterpolationType::Linear:
  default:
    return tt("timeline.linear", "Linear");
  }
}

QPolygonF keyframeShapePolygon(const QRectF &rect,
                               const ArtifactCore::InterpolationType type) {
  const QPointF c = rect.center();
  switch (type) {
  case ArtifactCore::InterpolationType::Constant:
    return QPolygonF{QPointF(rect.left(), rect.top()),
                     QPointF(rect.right(), rect.top()),
                     QPointF(rect.right(), rect.bottom()),
                     QPointF(rect.left(), rect.bottom())};
  case ArtifactCore::InterpolationType::EaseIn:
    return QPolygonF{QPointF(rect.right(), rect.top()),
                     QPointF(rect.right(), rect.bottom()),
                     QPointF(rect.left(), c.y())};
  case ArtifactCore::InterpolationType::EaseOut:
    return QPolygonF{QPointF(rect.left(), rect.top()),
                     QPointF(rect.right(), c.y()),
                     QPointF(rect.left(), rect.bottom())};
  case ArtifactCore::InterpolationType::EaseInOut:
    return QPolygonF{QPointF(c.x(), rect.top()),
                     QPointF(rect.right(), c.y()),
                     QPointF(c.x(), rect.bottom()),
                     QPointF(rect.left(), c.y())};
  case ArtifactCore::InterpolationType::Bezier:
    return QPolygonF{QPointF(c.x(), rect.top()),
                     QPointF(rect.right(), rect.top() + rect.height() * 0.28),
                     QPointF(rect.right(), rect.bottom() - rect.height() * 0.28),
                     QPointF(c.x(), rect.bottom()),
                     QPointF(rect.left(), rect.bottom() - rect.height() * 0.28),
                     QPointF(rect.left(), rect.top() + rect.height() * 0.28)};
  case ArtifactCore::InterpolationType::CatmullRom:
    return QPolygonF{QPointF(c.x(), rect.top()),
                     QPointF(rect.right(), rect.top() + rect.height() * 0.22),
                     QPointF(rect.right(), rect.bottom() - rect.height() * 0.22),
                     QPointF(c.x(), rect.bottom()),
                     QPointF(rect.left(), rect.bottom() - rect.height() * 0.22),
                     QPointF(rect.left(), rect.top() + rect.height() * 0.22)};
  case ArtifactCore::InterpolationType::Hermite:
    return QPolygonF{QPointF(c.x(), rect.top()),
                     QPointF(rect.right(), c.y()),
                     QPointF(rect.right() - rect.width() * 0.22, rect.bottom()),
                     QPointF(rect.left() + rect.width() * 0.22, rect.bottom()),
                     QPointF(rect.left(), c.y())};
  case ArtifactCore::InterpolationType::BounceIn:
  case ArtifactCore::InterpolationType::BounceOut:
  case ArtifactCore::InterpolationType::BounceInOut:
  case ArtifactCore::InterpolationType::ElasticIn:
  case ArtifactCore::InterpolationType::ElasticOut:
  case ArtifactCore::InterpolationType::ElasticInOut:
  case ArtifactCore::InterpolationType::BackOut:
  case ArtifactCore::InterpolationType::BackIn:
  case ArtifactCore::InterpolationType::BackInOut:
    return QPolygonF{QPointF(c.x(), rect.top()),
                     QPointF(rect.right(), rect.top() + rect.height() * 0.36),
                     QPointF(rect.right() - rect.width() * 0.18, rect.bottom()),
                     QPointF(rect.left() + rect.width() * 0.18, rect.bottom()),
                     QPointF(rect.left(), rect.top() + rect.height() * 0.36)};
  default:
    return QPolygonF{QPointF(c.x(), rect.top()),
                     QPointF(rect.right(), c.y()),
                     QPointF(c.x(), rect.bottom()),
                     QPointF(rect.left(), c.y())};
  }
}

double snappedKeyframeDragTargetFrame(
    const double originalFrame, const double rawDeltaFrames,
    const double currentFrame, const Qt::KeyboardModifiers modifiers,
    QString *outSnapLabel = nullptr) {
  double targetFrame = originalFrame + rawDeltaFrames;
  if (outSnapLabel) {
    outSnapLabel->clear();
  }

  if (modifiers & Qt::AltModifier) {
    if (outSnapLabel) {
      *outSnapLabel = QStringLiteral("snap override");
    }
    return targetFrame;
  }

  if (modifiers & Qt::ShiftModifier) {
    targetFrame = std::round(targetFrame / 10.0) * 10.0;
    if (outSnapLabel) {
      *outSnapLabel = QStringLiteral("10 frame increments");
    }
  }

  if (std::abs(targetFrame - currentFrame) <=
      kKeyframeSnapToPlayheadThresholdFrames) {
    targetFrame = currentFrame;
    if (outSnapLabel) {
      *outSnapLabel = QStringLiteral("current frame");
    }
  }

  return targetFrame;
}

double snappedGridFrame(double frame, double pixelsPerFrame);

double snapTimelineFrameToEditTargets(
    const double rawFrame, const QVector<ArtifactTimelineTrackPainterView::TrackClipVisual> &clips,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const double currentFrame, const double pixelsPerFrame,
    const Qt::KeyboardModifiers modifiers,
    QString *outSnapLabel = nullptr, const int ignoreClipIndex = -1) {
  double targetFrame = rawFrame;
  bool snappedToExplicitTarget = false;
  if (outSnapLabel) {
    outSnapLabel->clear();
  }

  if (modifiers & Qt::AltModifier) {
    if (outSnapLabel) {
      *outSnapLabel = QStringLiteral("snap override");
    }
    return targetFrame;
  }

  auto trySnap = [&](const double candidate, const QString &label) {
    if (std::abs(targetFrame - candidate) <= kKeyframeSnapToPlayheadThresholdFrames) {
      targetFrame = candidate;
      snappedToExplicitTarget = true;
      if (outSnapLabel) {
        *outSnapLabel = label;
      }
      return true;
    }
    return false;
  };

  if (modifiers & Qt::ShiftModifier) {
    targetFrame = std::round(targetFrame / 10.0) * 10.0;
    if (outSnapLabel) {
      *outSnapLabel = QStringLiteral("10 frame increments");
    }
  }

  if (trySnap(currentFrame, QStringLiteral("current frame"))) {
    return targetFrame;
  }

  if (auto *svc = ArtifactProjectService::instance()) {
    if (auto comp = svc->currentComposition().lock()) {
      const ArtifactCore::FrameRange workArea = comp->workAreaRange();
      if (trySnap(static_cast<double>(workArea.start()), QStringLiteral("work area start")) ||
          trySnap(static_cast<double>(workArea.end()), QStringLiteral("work area end"))) {
        return targetFrame;
      }
    }
  }

  for (int i = 0; i < clips.size(); ++i) {
    if (i == ignoreClipIndex) {
      continue;
    }
    const auto &clip = clips.at(i);
    if (trySnap(clip.startFrame, QStringLiteral("layer in point")) ||
        trySnap(clip.startFrame + clip.durationFrame, QStringLiteral("layer out point"))) {
      return targetFrame;
    }
  }

  for (const auto &marker : markers) {
    if (trySnap(marker.frame, QStringLiteral("keyframe"))) {
      return targetFrame;
    }
  }

  // Grid snap last, so an explicit target (playhead, work area, another clip's
  // in/out, a keyframe) always wins over the background grid. The step matches the
  // ruler's 1/2/5 major marks, so what the user sees is what the edit lands on.
  if (!snappedToExplicitTarget) {
    const double gridTarget = snappedGridFrame(rawFrame, pixelsPerFrame);
    if (std::abs(gridTarget - targetFrame) > 1e-9) {
      targetFrame = gridTarget;
      if (outSnapLabel) {
        *outSnapLabel = QStringLiteral("grid");
      }
    }
  }

  return targetFrame;
}

// Rounds to the ruler's major grid step, so snapping lands on the line the user can
// actually see. Falls back to the unmodified frame when the zoom is degenerate.
double snappedGridFrame(const double frame, const double pixelsPerFrame) {
  if (!(pixelsPerFrame > 0.0)) {
    return frame;
  }
  const double minMajorLabelPx = 120.0;
  int gridStep = 1;
  while (static_cast<double>(gridStep) * pixelsPerFrame < minMajorLabelPx) {
    if (gridStep == 1) {
      gridStep = 2;
    } else if (gridStep == 2) {
      gridStep = 5;
    } else {
      gridStep *= 2;
    }
  }
  return std::round(frame / gridStep) * gridStep;
}

int keyframeDragCollisionCount(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const QVector<int> &selectedIndices,
    const QVector<double> &selectedOrigFrames, const double deltaFrames,
    const double maxFrame) {
  if (selectedIndices.isEmpty() || selectedOrigFrames.isEmpty()) {
    return 0;
  }

  QSet<int> selectedIndexSet;
  QSet<QString> selectedTargetKeys;
  QSet<QString> occupiedTargetKeys;
  int collisionCount = 0;
  for (int i = 0; i < selectedIndices.size(); ++i) {
    const int selectedIndex = selectedIndices[i];
    if (selectedIndex < 0 || selectedIndex >= markers.size() ||
        i >= selectedOrigFrames.size()) {
      continue;
    }
    selectedIndexSet.insert(selectedIndex);
    const auto &marker = markers[selectedIndex];
    const qint64 mergedFrame = static_cast<qint64>(std::llround(std::clamp(
        selectedOrigFrames[i] + deltaFrames, 0.0,
        maxFrame)));
    const QString targetKey =
        keyframeSelectionKey(marker.layerId, marker.propertyPath, mergedFrame);
    if (selectedTargetKeys.contains(targetKey) ||
        occupiedTargetKeys.contains(targetKey)) {
      ++collisionCount;
      continue;
    }
    selectedTargetKeys.insert(targetKey);
    occupiedTargetKeys.insert(targetKey);
  }

  for (int i = 0; i < selectedIndices.size(); ++i) {
    const int selectedIndex = selectedIndices[i];
    if (selectedIndex < 0 || selectedIndex >= markers.size() ||
        i >= selectedOrigFrames.size()) {
      continue;
    }
    const qint64 targetFrameInt = static_cast<qint64>(std::llround(std::clamp(
        selectedOrigFrames[i] + deltaFrames, 0.0, maxFrame)));
    const QString targetKey =
        keyframeSelectionKey(markers[selectedIndex].layerId,
                             markers[selectedIndex].propertyPath,
                             targetFrameInt);
    for (int markerIndex = 0; markerIndex < markers.size(); ++markerIndex) {
      if (selectedIndexSet.contains(markerIndex)) {
        continue;
      }
      const auto &marker = markers[markerIndex];
      const qint64 markerFrame =
          static_cast<qint64>(std::llround(std::clamp(marker.frame, 0.0, maxFrame)));
      const QString existingKey =
          keyframeSelectionKey(marker.layerId, marker.propertyPath, markerFrame);
      if (existingKey == targetKey) {
        ++collisionCount;
        break;
      }
    }
  }

  return collisionCount;
}

void updateHoverToolTip(QWidget *widget, const QPoint &globalPos,
                        const QString &tooltipText, QString &currentTooltip) {
  if (!widget) {
    return;
  }
  if (tooltipText.isEmpty()) {
    if (!currentTooltip.isEmpty()) {
      QToolTip::hideText();
      currentTooltip.clear();
    }
    return;
  }
  if (tooltipText == currentTooltip) {
    return;
  }
  currentTooltip = tooltipText;
  QToolTip::showText(globalPos, tooltipText, widget);
}

HitResult hitTestClips(
    const QVector<ArtifactTimelineTrackPainterView::TrackClipVisual> &clips,
    const QVector<int> &heights, const QVector<int> &trackTops,
    const double mouseX, const double mouseY, const double ppf,
    const double xOffset, const double yOffset,
    const DragMode bodyMode = DragMode::MoveBody) {
  const double localMouseY = mouseY + yOffset;
  for (int i = clips.size() - 1; i >= 0; --i) {
    const auto &clip = clips[i];
    if (clip.trackIndex < 0 || clip.trackIndex >= heights.size())
      continue;
    const int trackTop = trackTopAt(trackTops, heights, clip.trackIndex);
    const int trackH = heights[clip.trackIndex];
    if (localMouseY < trackTop || localMouseY > trackTop + trackH)
      continue;
    const double clipX = clip.startFrame * ppf - xOffset;
    const double clipW = std::max(2.0, clip.durationFrame * ppf);
    if (clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Transition) {
      if (clip.selected) {
        if (mouseX >= clipX - edgeHitZone() &&
            mouseX <= clipX + edgeHitZone())
          return {DragMode::ResizeLeft, i};
        if (mouseX >= clipX + clipW - edgeHitZone() &&
            mouseX <= clipX + clipW + edgeHitZone())
          return {DragMode::ResizeRight, i};
        if (mouseX > clipX && mouseX < clipX + clipW)
          return {bodyMode, i};
      } else {
        const double markerCenter = clipX + clipW * 0.5;
        if (std::abs(mouseX - markerCenter) <= 10.0)
          return {DragMode::MoveBody, i};
      }
      continue;
    }
  }
  for (int i = 0; i < clips.size(); ++i) {
    const auto &clip = clips[i];
    if (clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Transition ||
        clip.trackIndex < 0 || clip.trackIndex >= heights.size())
      continue;
    const int trackTop = trackTopAt(trackTops, heights, clip.trackIndex);
    const int trackH = heights[clip.trackIndex];
    if (localMouseY < trackTop || localMouseY > trackTop + trackH)
      continue;
    const double clipX = clip.startFrame * ppf - xOffset;
    const double clipW = std::max(2.0, clip.durationFrame * ppf);
    if (mouseX >= clipX - edgeHitZone() && mouseX <= clipX + edgeHitZone())
      return {DragMode::ResizeLeft, i};
    if (mouseX >= clipX + clipW - edgeHitZone() &&
        mouseX <= clipX + clipW + edgeHitZone())
      return {DragMode::ResizeRight, i};
    if (mouseX > clipX && mouseX < clipX + clipW)
      return {bodyMode, i};
  }
  return {};
}

QPointF markerCenterFor(
    const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &marker,
    const QVector<int> &heights, const QVector<int> &trackTops,
    const double ppf, const double xOffset, const double yOffset) {
  if (marker.trackIndex < 0 || marker.trackIndex >= heights.size()) {
    return {};
  }
  const int trackTop = trackTopAt(trackTops, heights, marker.trackIndex);
  const int trackH = heights[marker.trackIndex];
  const int laneCount = std::max(1, marker.laneCount);
  const int laneIndex = std::clamp(marker.laneIndex, 0, laneCount - 1);
  const double laneOffset =
      (laneIndex - (laneCount - 1) * 0.5) * kMarkerLaneStep;
  const QString propertyPath = marker.propertyPath.trimmed();
  double minValue = 0.0;
  double maxValue = 0.0;
  bool hasAudioValueAxis = false;
  if (propertyPath == QStringLiteral("audio.volume")) {
    minValue = 0.0;
    maxValue = 2.0;
    hasAudioValueAxis = true;
  } else if (propertyPath == QStringLiteral("audio.pan")) {
    minValue = -1.0;
    maxValue = 1.0;
    hasAudioValueAxis = true;
  } else if (propertyPath == QStringLiteral("audio.clipGainDb")) {
    minValue = -60.0;
    maxValue = 12.0;
    hasAudioValueAxis = true;
  }
  double centerY = trackTop + trackH * 0.5;
  if (hasAudioValueAxis && marker.value.canConvert<double>()) {
    const double value = marker.value.toDouble();
    const double normalized = std::clamp(
        (value - minValue) / (maxValue - minValue), 0.0, 1.0);
    centerY = trackTop + trackH - 6.0 - normalized * (trackH - 12.0);
  }
  return QPointF(marker.frame * ppf - xOffset,
                 centerY - yOffset + laneOffset);
}

QPointF markerHandlePositionFor(
    const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &marker,
    const QVector<int> &heights, const QVector<int> &trackTops,
    const double ppf, const double xOffset, const double yOffset,
    const bool incoming) {
  const QPointF center =
      markerCenterFor(marker, heights, trackTops, ppf, xOffset, yOffset);
  if (center.isNull()) {
    return {};
  }
  const int trackHeight =
      marker.trackIndex >= 0 && marker.trackIndex < heights.size()
          ? heights[marker.trackIndex]
          : kDefaultTrackHeight;
  const qreal valueScale =
      std::max<qreal>(2.0, static_cast<qreal>(trackHeight) * 0.25);
  const qreal frameOffset =
      incoming ? marker.inHandleFrameOffset : marker.outHandleFrameOffset;
  const qreal valueOffset =
      incoming ? marker.inHandleValueOffset : marker.outHandleValueOffset;
  if (std::abs(frameOffset) < 0.001 && std::abs(valueOffset) < 0.0001) {
    return {};
  }
  return QPointF(center.x() + frameOffset * ppf,
                 center.y() - valueOffset * valueScale);
}

QRectF markerHitRectFor(
    const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &marker,
    const QVector<int> &heights, const QVector<int> &trackTops,
    const double ppf, const double xOffset, const double yOffset) {
  const QPointF center =
      markerCenterFor(marker, heights, trackTops, ppf, xOffset, yOffset);
  if (center.isNull()) {
    return {};
  }
  const qreal size = marker.laneCount > 1
      ? static_cast<qreal>(Artifact::Accessibility::scaledSize(10))
      : static_cast<qreal>(Artifact::Accessibility::scaledSize(11));
  return QRectF(center.x() - size, center.y() - size, size * 2.0, size * 2.0);
}

bool markerAtCurrentFrame(
    const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &marker,
    const double currentFrame) {
  return std::abs(marker.frame - currentFrame) < 0.5;
}

int nearestMarkerIndexToCurrentFrame(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>
        &markers,
    const double currentFrame) {
  int bestIndex = -1;
  double bestDistance = std::numeric_limits<double>::max();
  int bestPriority = std::numeric_limits<int>::max();
  for (int i = 0; i < markers.size(); ++i) {
    const auto &marker = markers[i];
    if (markerAtCurrentFrame(marker, currentFrame)) {
      continue;
    }
    const double distance = std::abs(marker.frame - currentFrame);
    const int priority = marker.selected ? 0 : (marker.selectedLayer ? 1 : 2);
    if (priority < bestPriority ||
        (priority == bestPriority && distance < bestDistance)) {
      bestPriority = priority;
      bestDistance = distance;
      bestIndex = i;
    }
  }
  return bestIndex;
}

int nearestMarkerIndexByFrameOrder(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>
        &markers,
    const QVector<int> &sortedIndices, const double currentFrame) {
  if (sortedIndices.isEmpty()) {
    return -1;
  }

  auto frameAt = [&markers, &sortedIndices](const int sortedIndex) {
    return markers[sortedIndices[sortedIndex]].frame;
  };

  int lower = 0;
  int upper = sortedIndices.size();
  while (lower < upper) {
    const int mid = lower + ((upper - lower) / 2);
    if (frameAt(mid) < currentFrame) {
      lower = mid + 1;
    } else {
      upper = mid;
    }
  }

  int bestIndex = -1;
  double bestDistance = std::numeric_limits<double>::max();
  int left = lower - 1;
  int right = lower;
  while (left >= 0 || right < sortedIndices.size()) {
    const double leftDistance =
        left >= 0 ? std::abs(frameAt(left) - currentFrame)
                  : std::numeric_limits<double>::max();
    const double rightDistance =
        right < sortedIndices.size()
            ? std::abs(frameAt(right) - currentFrame)
            : std::numeric_limits<double>::max();
    const double nextDistance = std::min(leftDistance, rightDistance);
    if (bestIndex >= 0 && nextDistance > bestDistance) {
      break;
    }

    const bool useLeft = leftDistance <= rightDistance;
    const int markerIndex = sortedIndices[useLeft ? left-- : right++];
    if (markerAtCurrentFrame(markers[markerIndex], currentFrame)) {
      continue;
    }
    bestIndex = markerIndex;
    bestDistance = nextDistance;
  }

  return bestIndex;
}

QRect normalizedSelectionRect(const QPoint &anchor, const QPoint &current) {
  return QRect(anchor, current).normalized();
}

QSet<QString> markerKeysInSelectionRect(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>
        &markers,
    const QVector<int> &heights, const QVector<int> &trackTops,
    const double ppf, const double xOffset, const double yOffset,
    const QRect &selectionRect) {
  QSet<QString> keys;
  if (selectionRect.isNull() || selectionRect.width() <= 0 ||
      selectionRect.height() <= 0) {
    return keys;
  }

  const QRectF rect(selectionRect);
  for (const auto &marker : markers) {
    const QRectF hitRect =
        markerHitRectFor(marker, heights, trackTops, ppf, xOffset, yOffset);
    if (!hitRect.isValid() || !rect.intersects(hitRect)) {
      continue;
    }
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    keys.insert(keyframeSelectionKey(marker.layerId, marker.propertyPath, frame));
  }
  return keys;
}

bool applyMarkerSelectionSet(
    QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    QSet<QString> &selectedKeys, const QSet<QString> &nextSelection) {
  if (selectedKeys == nextSelection) {
    return false;
  }
  selectedKeys = nextSelection;
  applyMarkerSelectionFlags(markers, selectedKeys);
  return true;
}

QRectF
clipRectFor(const ArtifactTimelineTrackPainterView::TrackClipVisual &clip,
            const QVector<int> &heights, const QVector<int> &trackTops,
            const double ppf, const double xOffset, const double yOffset) {
  if (clip.trackIndex < 0 || clip.trackIndex >= heights.size()) {
    return {};
  }

  const int trackTop = trackTopAt(trackTops, heights, clip.trackIndex);
  const int trackH = heights[clip.trackIndex];
  const double clipX = clip.startFrame * ppf - xOffset;
  const double clipW = std::max(2.0, clip.durationFrame * ppf);
  return QRectF(clipX, trackTop + 2.0 - yOffset, clipW,
                std::max(8, trackH - 4));
}

QRectF sourceClipRectFor(
    const ArtifactTimelineTrackPainterView::TrackClipVisual &clip,
    const QVector<int> &heights, const QVector<int> &trackTops,
    const double ppf, const double xOffset, const double yOffset) {
  if (!clip.hasTrimSourceRange || clip.trackIndex < 0 ||
      clip.trackIndex >= heights.size()) {
    return {};
  }

  const int trackTop = trackTopAt(trackTops, heights, clip.trackIndex);
  const int trackH = heights[clip.trackIndex];
  const double clipX = clip.trimMinStartFrame * ppf - xOffset;
  const double clipW =
      std::max(2.0, (clip.trimMaxEndFrame - clip.trimMinStartFrame) * ppf);
  return QRectF(clipX, trackTop + 2.0 - yOffset, clipW,
                std::max(8, trackH - 4));
}

QPointF markerCenterFor(
    const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &marker,
    const QVector<int> &heights, const QVector<int> &trackTops,
    const double ppf, const double xOffset, const double yOffset);

struct KeyframeConnectionSegment {
  QPointF from;
  QPointF to;
  QPointF control1;
  QPointF control2;
  QColor color;
};

bool shouldDrawConnectionSegment(const KeyframeConnectionSegment &segment,
                                 const double ppf, const QRect &dirtyRect) {
  const qreal dx = segment.to.x() - segment.from.x();
  const qreal dy = segment.to.y() - segment.from.y();
  const qreal length = std::hypot(dx, dy);
  if (length < 9.0) {
    return false;
  }
  if (ppf < 0.65 && std::abs(dx) < 10.0) {
    return false;
  }
  if (ppf < 0.9 && length < 22.0) {
    return false;
  }
  const qreal minX = std::min({segment.from.x(), segment.to.x(), segment.control1.x(),
                               segment.control2.x()});
  const qreal maxX = std::max({segment.from.x(), segment.to.x(), segment.control1.x(),
                               segment.control2.x()});
  const qreal minY = std::min({segment.from.y(), segment.to.y(), segment.control1.y(),
                               segment.control2.y()});
  const qreal maxY = std::max({segment.from.y(), segment.to.y(), segment.control1.y(),
                               segment.control2.y()});
  const QRectF bounds(QPointF(minX, minY), QPointF(maxX, maxY));
  const QRectF paddedBounds = bounds.normalized().adjusted(-3.0, -3.0, 3.0, 3.0);
  return dirtyRect.intersects(paddedBounds.toAlignedRect());
}

QVector<KeyframeConnectionSegment> collectKeyframeConnectionSegments(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const QVector<int> &heights, const QVector<int> &trackTops,
    const double ppf, const double xOffset, const double yOffset) {
  QVector<KeyframeConnectionSegment> segments;
  if (markers.size() < 2) {
    return segments;
  }

  struct GroupItem {
    double frame = 0.0;
    int markerIndex = -1;
  };

  QHash<QString, QVector<GroupItem>> groups;
  groups.reserve(markers.size());
  for (int i = 0; i < markers.size(); ++i) {
    const auto &marker = markers[i];
    if (marker.trackIndex < 0 || marker.trackIndex >= heights.size()) {
      continue;
    }
    const QString key = QStringLiteral("%1|%2|%3")
                            .arg(marker.layerId.toString(),
                                 marker.propertyPath,
                                 QString::number(marker.trackIndex));
    groups[key].push_back(GroupItem{marker.frame, i});
  }

  for (auto it = groups.begin(); it != groups.end(); ++it) {
    auto &group = it.value();
    if (group.size() < 2) {
      continue;
    }

    std::sort(group.begin(), group.end(), [](const GroupItem &lhs, const GroupItem &rhs) {
      if (lhs.frame != rhs.frame) {
        return lhs.frame < rhs.frame;
      }
      return lhs.markerIndex < rhs.markerIndex;
    });

    for (int i = 1; i < group.size(); ++i) {
      const auto &fromMarker = markers[group[i - 1].markerIndex];
      const auto &toMarker = markers[group[i].markerIndex];
      const QPointF from =
          markerCenterFor(fromMarker, heights, trackTops, ppf, xOffset, yOffset);
      const QPointF to =
          markerCenterFor(toMarker, heights, trackTops, ppf, xOffset, yOffset);
      if (from.isNull() || to.isNull()) {
        continue;
      }
      QPointF control1((from.x() + to.x()) * 0.5, from.y());
      QPointF control2((from.x() + to.x()) * 0.5, to.y());
      if (fromMarker.outgoingBezier) {
        const QPointF handle = markerHandlePositionFor(
            fromMarker, heights, trackTops, ppf, xOffset, yOffset, false);
        if (!handle.isNull()) {
          control1 = handle;
        }
      }
      if (toMarker.incomingBezier) {
        const QPointF handle = markerHandlePositionFor(
            toMarker, heights, trackTops, ppf, xOffset, yOffset, true);
        if (!handle.isNull()) {
          control2 = handle;
        }
      }
      QColor color = fromMarker.selectedLayer ? fromMarker.color.lighter(120)
                                              : fromMarker.color.lighter(108);
      color.setAlpha(fromMarker.selected ? 110 : (fromMarker.selectedLayer ? 92 : 72));
      segments.push_back({from, to, control1, control2, color});
    }
  }

  return segments;
}

MarkerHitResult hitTestMarkers(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>
        &markers,
    const QVector<int> &heights, const QVector<int> &trackTops,
    const double mouseX, const double mouseY, const double ppf,
    const double xOffset, const double yOffset) {
  for (int i = 0; i < markers.size(); ++i) {
    const auto &marker = markers[i];
    if (marker.trackIndex < 0 || marker.trackIndex >= heights.size()) {
      continue;
    }
    const QPointF center =
        markerCenterFor(marker, heights, trackTops, ppf, xOffset, yOffset);
    if (center.isNull()) {
      continue;
    }
    const qreal hitSize = marker.laneCount > 1 ? 12.0 : 14.0;
    const QRectF hitRect(center.x() - hitSize, center.y() - hitSize,
                         hitSize * 2.0, hitSize * 2.0);
    if (hitRect.contains(QPointF(mouseX, mouseY))) {
      return {i};
    }
  }
  return {};
}

QVector<ArtifactAbstractLayerPtr> selectedTimelineLayers() {
  QVector<ArtifactAbstractLayerPtr> layers;
  if (auto *app = ArtifactApplicationManager::instance()) {
    if (auto *selection = app->layerSelectionManager()) {
      const auto selected = selection->selectedLayers();
      layers.reserve(selected.size());
      for (const auto &layer : selected) {
        layers.push_back(layer);
      }
      if (layers.isEmpty()) {
        if (auto current = selection->currentLayer()) {
          layers.push_back(current);
        }
      }
    }
  }
  return layers;
}

std::optional<int> trackIndexAt(const QVector<int> &heights,
                                const QVector<int> &trackTops,
                                const double mouseY,
                                const double yOffset) {
  const double localMouseY = mouseY + yOffset;
  for (int i = 0; i < heights.size(); ++i) {
    const int trackTop = trackTopAt(trackTops, heights, i);
    const int trackHeight = heights[i];
    if (localMouseY >= trackTop && localMouseY <= trackTop + trackHeight) {
      return i;
    }
  }
  return std::nullopt;
}

QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>
collectKeyframeMarkers(const ArtifactCompositionPtr &composition,
                       const ArtifactLayerSelectionManager *selectionManager,
                       const QVector<TimelineRowDescriptor> &trackRows,
                       const ArtifactTimelineTrackPainterView::PropertyChannelFilter filter,
                       const QSet<QString>& selectedPropertyPaths = {}) {
  QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> markers;
  if (!composition || trackRows.isEmpty()) {
    return markers;
  }

  QSet<ArtifactAbstractLayerPtr> highlightLayers;
  if (selectionManager) {
    highlightLayers = selectionManager->selectedLayers();
    if (highlightLayers.isEmpty()) {
      if (auto currentLayer = selectionManager->currentLayer()) {
        highlightLayers.insert(currentLayer);
      }
    }
  }

  const double fps = safeTimelineFrameRate(composition);
  for (int trackIndex = 0; trackIndex < trackRows.size(); ++trackIndex) {
    const auto &row = trackRows[trackIndex];
    if (row.kind != TimelineRowKind::Property || row.layerId.isNil()) {
      continue;
    }
    const QString propertyPath = row.propertyPath.trimmed();
    if (propertyPath.isEmpty()) {
      continue;
    }
    const QString lowerPath = propertyPath.toLower();
    const bool isTransform = lowerPath.startsWith(QStringLiteral("transform."));
    const bool isAudio = lowerPath == QStringLiteral("audio.volume") ||
                         lowerPath == QStringLiteral("audio.pan") ||
                         lowerPath == QStringLiteral("audio.clipgaindb");
    const bool isEffect = lowerPath.startsWith(QStringLiteral("effect.")) || lowerPath.startsWith(QStringLiteral("effects."));
    if ((filter == ArtifactTimelineTrackPainterView::PropertyChannelFilter::Transform && !isTransform) || (filter == ArtifactTimelineTrackPainterView::PropertyChannelFilter::Audio && !isAudio) || (filter == ArtifactTimelineTrackPainterView::PropertyChannelFilter::Effect && !isEffect)) continue;
    if (!selectedPropertyPaths.isEmpty() && !selectedPropertyPaths.contains(propertyPath)) continue;

    const auto layer = composition->layerById(row.layerId);
    if (!layer) {
      continue;
    }
    const auto property = layer->getProperty(propertyPath);
    if (!property || !property->isAnimatable()) {
      continue;
    }
    const auto keyframes = property->getKeyFrames();
    if (keyframes.empty()) {
      continue;
    }

    const bool selectedLayer = highlightLayers.contains(layer);
    for (int k = 0; k < static_cast<int>(keyframes.size()); ++k) {
      const auto &keyframe = keyframes[k];
      const auto *prevKeyframe = k > 0 ? &keyframes[k - 1] : nullptr;
      const qint64 frame =
          keyframe.time.rescaledTo(static_cast<int64_t>(std::round(fps)));
      auto isEased = [](const ArtifactCore::KeyFrame &kf) {
        return kf.interpolation != InterpolationType::Linear &&
               kf.interpolation != InterpolationType::Constant;
      };
      const bool incomingEased = prevKeyframe && isEased(*prevKeyframe);
      const bool outgoingEased = isEased(keyframe);
      const bool incomingBezier =
          prevKeyframe && prevKeyframe->interpolation == InterpolationType::Bezier;
      const bool outgoingBezier =
          keyframe.interpolation == InterpolationType::Bezier;
      const bool eased = incomingEased || outgoingEased;
      const bool bezier = incomingBezier || outgoingBezier;
      QColor color =
          keyframeInterpolationColor(keyframe.interpolation, selectedLayer);
      color.setAlpha(selectedLayer ? 255 : 245);
      const QColor labelColor =
          keyframeColorLabelColor(keyframe.colorLabel);
      ArtifactTimelineTrackPainterView::KeyframeMarkerVisual marker;
      marker.layerId = layer->id();
      marker.soft = keyframe.soft;
      marker.propertyPath = propertyPath;
      marker.trackIndex = trackIndex;
      marker.frame = static_cast<double>(frame);
      marker.label = row.label.isEmpty()
                         ? ArtifactTimelineKeyframeModel::
                               displayLabelForPropertyPath(propertyPath)
                         : row.label;
      marker.color = color;
      marker.labelColor = labelColor;
      marker.value = keyframe.value;
      marker.selectedLayer = selectedLayer;
      marker.eased = eased;
      marker.incomingEased = incomingEased;
      marker.outgoingEased = outgoingEased;
      marker.incomingBezier = incomingBezier;
      marker.outgoingBezier = outgoingBezier;
      marker.bezier = bezier;
      marker.roving = keyframe.roving;
      marker.interpolation = keyframe.interpolation;
      marker.anchor = keyframe.anchor;
      marker.laneCount = 1;
      marker.laneIndex = 0;
      markers.push_back(std::move(marker));
    }
  }

  std::sort(markers.begin(), markers.end(),
            [](const auto &lhs, const auto &rhs) {
              if (lhs.trackIndex != rhs.trackIndex) {
                return lhs.trackIndex < rhs.trackIndex;
              }
              if (lhs.frame != rhs.frame) {
                return lhs.frame < rhs.frame;
              }
              if (lhs.propertyPath != rhs.propertyPath) {
                return lhs.propertyPath < rhs.propertyPath;
              }
              return lhs.laneIndex < rhs.laneIndex;
            });

  for (int i = 0; i < markers.size();) {
    const int trackIndex = markers[i].trackIndex;
    const qint64 frame = static_cast<qint64>(std::llround(markers[i].frame));
    int j = i + 1;
    while (j < markers.size() && markers[j].trackIndex == trackIndex &&
           static_cast<qint64>(std::llround(markers[j].frame)) == frame) {
      ++j;
    }
    const int laneCount = std::max(1, j - i);
    for (int lane = i; lane < j; ++lane) {
      markers[lane].laneCount = laneCount;
      markers[lane].laneIndex = lane - i;
    }
    i = j;
  }

  return markers;
}

bool applyKeyframeEditAtFrame(const ArtifactCompositionPtr &composition,
                              const ArtifactAbstractLayerPtr &layer,
                              const QString &propertyPath,
                              const qint64 frame, const bool removeKeyframes) {
  if (!composition || !layer || propertyPath.trimmed().isEmpty()) {
    return false;
  }

  const RationalTime nowTime(frame, timelineFrameRateScale(composition));

  const ArtifactCore::AbstractPropertyPtr property =
      findLayerPropertyByPath(layer, propertyPath);

  if (!property || !property->isAnimatable()) {
    return false;
  }

  bool changed = false;
  const auto beforeKeyframes = property->getKeyFrames();
  if (removeKeyframes) {
    if (property->hasKeyFrameAt(nowTime)) {
      property->removeKeyFrame(nowTime);
      changed = true;
    }
  } else {
    const QVariant value = property->interpolateValue(nowTime);
    property->addKeyFrame(nowTime,
                          value.isValid() ? value : property->getValue());
    changed = true;
  }

  if (changed) {
    if (auto *mgr = UndoManager::instance()) {
    if (!mgr->push(std::make_unique<SetLayerPropertyKeyframesCommand>(
              layer, propertyPath, beforeKeyframes, property->getKeyFrames(),
              removeKeyframes ? QStringLiteral("Remove Keyframe")
                              : QStringLiteral("Add Keyframe")))) {
        restorePropertyKeyframes(property, beforeKeyframes);
        if (propertyPath.startsWith(QStringLiteral("deformation2D."))) {
          layer->syncDeformation2DControlProperty(propertyPath);
        }
        return false;
      }
    }
    layer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(LayerChangedEvent{
        composition ? composition->id().toString() : QString(),
        layer->id().toString(), LayerChangedEvent::ChangeType::Modified});
  }
  return changed;
}

bool removeSelectedKeyframeMarkers(
    const ArtifactCompositionPtr &composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers) {
  if (!composition || markers.isEmpty()) {
    return false;
  }

  const double lastFrame = std::max(
      0.0, static_cast<double>(composition->frameRange().duration() - 1));
  QSet<QString> uniqueKeys;
  bool changed = false;
  for (const auto &marker : markers) {
    const qint64 frame =
        static_cast<qint64>(std::llround(std::clamp(marker.frame, 0.0, lastFrame)));
    const QString selectionKey =
        keyframeSelectionKey(marker.layerId, marker.propertyPath, frame);
    if (uniqueKeys.contains(selectionKey)) {
      continue;
    }
    uniqueKeys.insert(selectionKey);

    const auto layer = composition->layerById(marker.layerId);
    if (!layer) {
      continue;
    }
    const auto property = findLayerPropertyByPath(layer, marker.propertyPath);
    if (!property || !property->isAnimatable()) {
      continue;
    }
    const RationalTime time(frame, timelineFrameRateScale(composition));
    if (!property->hasKeyFrameAt(time)) {
      continue;
    }

    property->removeKeyFrame(time);
    if (marker.propertyPath.startsWith(QStringLiteral("deformation2D."))) {
      layer->syncDeformation2DControlProperty(marker.propertyPath);
    }
    layer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{composition->id().toString(), layer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
    changed = true;
  }

  return changed;
}

QJsonArray serializeSelectedKeyframeMarkers(
    const ArtifactCompositionPtr &composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers) {
  QJsonArray keyframes;
  if (!composition || markers.isEmpty()) {
    return keyframes;
  }

  QSet<QString> seen;
  for (const auto &marker : markers) {
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    const QString dedupeKey =
        QStringLiteral("%1|%2|%3").arg(marker.layerId.toString(), marker.propertyPath,
                                        QString::number(frame));
    if (seen.contains(dedupeKey)) {
      continue;
    }
    seen.insert(dedupeKey);

    const auto layer = composition->layerById(marker.layerId);
    if (!layer) {
      continue;
    }
    const auto property = findLayerPropertyByPath(layer, marker.propertyPath);
    if (!property) {
      continue;
    }

    const RationalTime time(frame, timelineFrameRateScale(composition));
    const auto keyframesAtProperty = property->getKeyFrames();
    const auto it = std::find_if(keyframesAtProperty.cbegin(),
                                 keyframesAtProperty.cend(),
                                 [&time](const ArtifactCore::KeyFrame &keyframe) {
                                   return keyframe.time == time;
                                 });
    if (it == keyframesAtProperty.cend()) {
      continue;
    }

    QJsonObject record;
    record.insert(QStringLiteral("layerId"), marker.layerId.toString());
    record.insert(QStringLiteral("propertyPath"), marker.propertyPath);
    record.insert(QStringLiteral("frame"), static_cast<qint64>(frame));
    // Source time base: paste reinterprets frames in the target comp scale,
    // so carry the rational instant for cross-fps paste.
    record.insert(QStringLiteral("timeValue"),
                  static_cast<qint64>(it->time.value()));
    record.insert(QStringLiteral("timeScale"),
                  static_cast<qint64>(it->time.scale()));
    record.insert(QStringLiteral("value"), QJsonValue::fromVariant(it->value));
    record.insert(QStringLiteral("interpolation"),
                  static_cast<int>(it->interpolation));
    record.insert(QStringLiteral("anchor"), static_cast<int>(it->anchor));
    record.insert(QStringLiteral("colorLabel"), static_cast<int>(it->colorLabel));
    record.insert(QStringLiteral("soft"), it->soft);
    record.insert(QStringLiteral("roving"), it->roving);
    record.insert(QStringLiteral("cp1_x"), it->cp1_x);
    record.insert(QStringLiteral("cp1_y"), it->cp1_y);
    record.insert(QStringLiteral("cp2_x"), it->cp2_x);
    record.insert(QStringLiteral("cp2_y"), it->cp2_y);
    keyframes.append(record);
  }

  return keyframes;
}

// Copy records carry their source time base so cross-fps paste keeps the
// rational instant instead of reinterpreting frame numbers. Records written
// before timeValue/timeScale fall back to frame numbers in the target scale,
// which reproduces the old behaviour exactly.
RationalTime pasteRecordSourceTime(const QJsonObject& record,
                                   int64_t fallbackScale) {
  if (record.contains(QStringLiteral("timeValue")) &&
      record.contains(QStringLiteral("timeScale"))) {
    int64_t scale =
        record.value(QStringLiteral("timeScale")).toVariant().toLongLong();
    if (scale <= 0) {
      scale = fallbackScale;
    }
    return RationalTime(
        record.value(QStringLiteral("timeValue")).toVariant().toLongLong(),
        scale);
  }
  return RationalTime(
      record.value(QStringLiteral("frame")).toVariant().toLongLong(),
      fallbackScale);
}

bool pasteKeyframesToLayers(
    const ArtifactCompositionPtr &composition,
    const QVector<ArtifactAbstractLayerPtr> &targetLayers,
    const QJsonArray &records,
    const qint64 targetFrame,
    QSet<QString> *outSelectionKeys = nullptr,
    int *outMergedExistingKeyframeCount = nullptr) {
  if (!composition || targetLayers.isEmpty() || records.isEmpty()) {
    return false;
  }

  QVector<QJsonObject> sourceRecords;
  sourceRecords.reserve(records.size());
  const int64_t targetScale = timelineFrameRateScale(composition);
  RationalTime minSourceTime(0, targetScale);
  bool hasMinSourceTime = false;
  for (const auto &value : records) {
    if (!value.isObject()) {
      continue;
    }
    const QJsonObject record = value.toObject();
    if (record.value(QStringLiteral("propertyPath")).toString().trimmed().isEmpty()) {
      continue;
    }
    const RationalTime sourceTime =
        pasteRecordSourceTime(record, targetScale);
    if (!hasMinSourceTime || sourceTime < minSourceTime) {
      minSourceTime = sourceTime;
      hasMinSourceTime = true;
    }
    sourceRecords.push_back(record);
  }

  if (sourceRecords.isEmpty() || !hasMinSourceTime) {
    return false;
  }

  if (outSelectionKeys) {
    outSelectionKeys->clear();
  }
  if (outMergedExistingKeyframeCount) {
    *outMergedExistingKeyframeCount = 0;
  }
  int mergedExistingKeyframeCount = 0;

  bool changed = false;
  for (const auto &layer : targetLayers) {
    if (!layer) {
      continue;
    }
    bool layerChanged = false;
    for (const auto &record : sourceRecords) {
      const QString propertyPath =
          record.value(QStringLiteral("propertyPath")).toString();
      const auto property = findLayerPropertyByPath(layer, propertyPath);
      if (!property || !property->isAnimatable()) {
        continue;
      }

      const RationalTime sourceTime =
          pasteRecordSourceTime(record, targetScale);
      const RationalTime shifted =
          RationalTime(targetFrame, targetScale) + (sourceTime - minSourceTime);
      const qint64 newFrame =
          std::max<qint64>(0, shifted.rescaledTo(targetScale));
      const RationalTime time(newFrame, targetScale);
      const QVariant value = record.value(QStringLiteral("value")).toVariant();
      const auto interpolationValue =
          static_cast<ArtifactCore::InterpolationType>(
              record.value(QStringLiteral("interpolation"))
                  .toInt(static_cast<int>(ArtifactCore::InterpolationType::Linear)));
      const auto anchorValue =
          static_cast<ArtifactCore::KeyFrame::Anchor>(
              record.value(QStringLiteral("anchor"))
                  .toInt(static_cast<int>(ArtifactCore::KeyFrame::Anchor::Absolute)));
      const auto colorLabelValue =
          static_cast<ArtifactCore::KeyFrame::ColorLabel>(
              record.value(QStringLiteral("colorLabel"))
                  .toInt(static_cast<int>(ArtifactCore::KeyFrame::ColorLabel::None)));
      const bool roving = record.value(QStringLiteral("roving")).toBool(false);
      const float cp1_x =
          static_cast<float>(record.value(QStringLiteral("cp1_x")).toDouble(0.42));
      const float cp1_y =
          static_cast<float>(record.value(QStringLiteral("cp1_y")).toDouble(0.0));
      const float cp2_x =
          static_cast<float>(record.value(QStringLiteral("cp2_x")).toDouble(0.58));
      const float cp2_y =
          static_cast<float>(record.value(QStringLiteral("cp2_y")).toDouble(1.0));

      if (property->hasKeyFrameAt(time)) {
        ++mergedExistingKeyframeCount;
      }
      property->addKeyFrame(time, value.isValid() ? value : property->getValue(),
                            interpolationValue, cp1_x, cp1_y, cp2_x, cp2_y,
                            roving);
      property->setKeyFrameAnchorAt(time, anchorValue);
      property->setKeyFrameColorLabelAt(time, colorLabelValue);
      property->setKeyFrameSoftAt(time, record.value(QStringLiteral("soft")).toBool(false));
      if (outSelectionKeys) {
        outSelectionKeys->insert(
            keyframeSelectionKey(layer->id(), propertyPath, newFrame));
      }
      layerChanged = true;
    }
    if (layerChanged) {
      layer->setDirty(LayerDirtyFlag::Property);
      layer->changed();
      ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
          LayerChangedEvent{composition->id().toString(),
                            layer->id().toString(),
                            LayerChangedEvent::ChangeType::Modified});
      changed = true;
    }
  }

  if (outMergedExistingKeyframeCount) {
    *outMergedExistingKeyframeCount = mergedExistingKeyframeCount;
  }

  return changed;
}

bool duplicateSelectedKeyframeMarkersAtFrame(
    const ArtifactCompositionPtr &composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const qint64 targetFrame,
    QSet<QString> *outSelectionKeys = nullptr,
    int *outMergedExistingKeyframeCount = nullptr) {
  if (!composition || markers.isEmpty()) {
    return false;
  }

  const auto targetLayers = [&]() {
    QVector<ArtifactAbstractLayerPtr> layers;
    QSet<LayerID> seen;
    for (const auto &marker : markers) {
      if (seen.contains(marker.layerId)) {
        continue;
      }
      seen.insert(marker.layerId);
      const auto layer = composition->layerById(marker.layerId);
      if (layer) {
        layers.push_back(layer);
      }
    }
    return layers;
  }();

  if (targetLayers.isEmpty()) {
    return false;
  }

  const QJsonArray records = serializeSelectedKeyframeMarkers(composition, markers);
  if (records.isEmpty()) {
    return false;
  }

  return pasteKeyframesToLayers(composition, targetLayers, records, targetFrame,
                                outSelectionKeys, outMergedExistingKeyframeCount);
}

bool applyTimelineLayerRangeEdit(const ArtifactAbstractLayerPtr &layer,
                                 const qint64 startFrame,
                                 const qint64 durationFrame,
                                 const bool preserveExistingDuration) {
  if (!layer) {
    return false;
  }

  const qint64 oldInPoint = layer->inPoint().framePosition();
  const qint64 oldOutPoint = layer->outPoint().framePosition();
  const qint64 oldStartTime = layer->startTime().framePosition();
  const qint64 oldDuration = std::max<qint64>(1, oldOutPoint - oldInPoint);

  const qint64 inPoint = std::max<qint64>(0, startFrame);
  const qint64 outPoint =
      preserveExistingDuration
          ? std::max<qint64>(inPoint + 1, inPoint + oldDuration)
          : std::max<qint64>(inPoint + 1, startFrame + durationFrame);
  const qint64 inPointDelta = inPoint - oldInPoint;

  layer->setInPoint(FramePosition(inPoint));
  layer->setOutPoint(FramePosition(outPoint));

  if (!preserveExistingDuration && inPointDelta != 0) {
    layer->setStartTime(FramePosition(oldStartTime + inPointDelta));
  }

  if (preserveExistingDuration && inPointDelta != 0) {
    auto *composition =
        static_cast<ArtifactAbstractComposition *>(layer->composition());
    const int64_t frameScale = timelineFrameRateScale(composition);
    for (const auto &group : layer->getLayerPropertyGroups()) {
      if (ArtifactTimelineKeyframeModel::shouldHideTimelinePropertyGroup(group)) {
        continue;
      }
      for (const auto &property : group.sortedProperties()) {
        if (!property || !property->isAnimatable()) {
          continue;
        }

        const auto keyframes = property->getKeyFrames();
        if (keyframes.empty()) {
          continue;
        }

        property->clearKeyFrames();
        for (const auto &keyframe : keyframes) {
          const int64_t oldFrame = keyframe.time.rescaledTo(frameScale);
          const int64_t newFrame =
              std::max<int64_t>(0, oldFrame + inPointDelta);
          property->addKeyFrame(
              RationalTime(newFrame, frameScale),
              keyframe.value.isValid() ? keyframe.value : property->getValue(),
              keyframe.interpolation, keyframe.cp1_x, keyframe.cp1_y,
              keyframe.cp2_x, keyframe.cp2_y, keyframe.roving);
        }
      }
    }
    const QJsonObject deformation = layer->deformation2DData();
    const QString controlsKey =
        LayerAbstractUtilities::deformationControlsKey(
            deformation.value(QStringLiteral("mode")).toString());
    for (const QJsonValue& controlValue :
         deformation.value(controlsKey).toArray()) {
      const QString id = controlValue.toObject().value(
          QStringLiteral("id")).toString();
      if (id.isEmpty()) continue;
      for (const QString& axis : {QStringLiteral("x"), QStringLiteral("y")}) {
        const QString path = QStringLiteral("deformation2D.%1.%2").arg(id, axis);
        const auto property = findLayerPropertyByPath(layer, path);
        if (!property || !property->isAnimatable()) continue;
        layer->syncDeformation2DControlProperty(path);
      }
    }
  }

  return oldInPoint != inPoint || oldOutPoint != outPoint ||
         oldStartTime != layer->startTime().framePosition();
}
} // namespace

class ArtifactTimelineTrackPainterView::Impl {
public:
  Impl();
  ~Impl();

  double durationFrames_ = 300.0;
  double currentFrame_ = 0.0;
  LayerID contextLayerId_;
  QString contextPropertyPath_;
  double pixelsPerFrame_ = 2.0;
  ArtifactTimelineTrackPainterView::ClipBarStyle clipBarStyle_ =
      ArtifactTimelineTrackPainterView::ClipBarStyle::SoftBevel;
  double horizontalOffset_ = 0.0;
  double verticalOffset_ = 0.0;
  QVector<int> trackHeights_;
  QVector<int> trackTops_;
  QVector<TrackClipVisual> clips_;
  QVector<QVector<int>> clipIndicesByTrack_;
  QVector<CompositionMarkerVisual> compositionMarkers_;
  QVector<LayerMarkerVisual> layerMarkers_;
  QVector<TimelineRowDescriptor> trackRows_;
  // GPU snapshot cache key: bumped on every visual-data mutation below.
  quint64 visualRevision_ = 0;
  std::function<void()> graphEditorToggleCallback_;

  // ドラッグ / ホバー状態
  DragMode dragMode_ = DragMode::None;
  int dragClipIndex_ = -1;
  double dragStartX_ = 0.0;
  double dragOrigStartFrame_ = 0.0;
  double dragOrigDuration_ = 0.0;
  double dragOrigTrimMinStartFrame_ = 0.0;
  double dragOrigTrimMaxEndFrame_ = 0.0;
  int hoverClipIndex_ = -1;
  DragMode hoverEdge_ = DragMode::None;
  int hoverMarkerIndex_ = -1;
  int hoverAreaIndex_ = -1;
  QPoint hoverReadoutPosition_;
  qint64 hoverReadoutFrame_ = 0;
  QString hoverReadoutText_ = QStringLiteral("F 0");
  bool hoverReadoutVisible_ = false;
  int dragMarkerIndex_ = -1;
  int dragHandleMarkerIndex_ = -1;
  bool dragHandleIncoming_ = false;
  double dragHandleOrigFrameOffset_ = 0.0;
  double dragHandleOrigValueOffset_ = 0.0;
  bool draggingHandle_ = false;
  int audioFadeDragClipIndex_ = -1;
  bool audioFadeDragIn_ = false;
  bool audioFadeDragging_ = false;
  QPoint audioFadeDragStartPoint_;
  double audioFadeDragOrigFrames_ = 0.0;
  int dragAreaIndex_ = -1;
  KeyframeAreaHitPart dragAreaPart_ = KeyframeAreaHitPart::None;
  QPoint dragMarkerStartPoint_;
  QPoint dragAreaStartPoint_;
  double dragMarkerOrigFrame_ = 0.0;
  double dragMarkerTargetFrame_ = 0.0;
  qint64 dragMarkerLastPaintFrame_ = std::numeric_limits<qint64>::min();
  double dragAreaOrigStartFrame_ = 0.0;
  double dragAreaOrigEndFrame_ = 0.0;
  double dragAreaPivotFrame_ = 0.0;
  QString dragMarkerSnapLabel_;
  bool proportionalEditingEnabled_ = false;
  double proportionalEditRadius_ = 12.0;

  // Waveform render cache: keyed by clipId, stores rendered QImage + rect size
  struct WaveformRenderEntry {
    QImage image;
    QSizeF size;
  };
  QHash<QString, WaveformRenderEntry> waveformRenderCache_;
  QString dragAreaSnapLabel_;
  QVector<int> dragMarkerSelectionIndices_;
  QVector<double> dragMarkerSelectionOrigFrames_;
  QVector<QVariant> dragMarkerSelectionOrigValues_;
  QVector<KeyframePropertySnapshot> dragMarkerBeforeSnapshots_;
  QVector<std::optional<ArtifactCore::PropertyType>> dragMarkerSelectionOrigTypes_;
  QVector<int> dragAreaSelectionIndices_;
  QVector<double> dragAreaSelectionOrigFrames_;
  QVariant dragAreaValue_;
  bool pendingMarkerSingleClick_ = false;
  QString pendingMarkerSingleClickKey_;
  QString pendingMarkerSingleClickLabel_;
  double pendingMarkerSingleClickFrame_ = 0.0;
  bool draggingMarker_ = false;
  bool dragMarkerValueChanged_ = false;
  bool panning_ = false;
  QPoint lastPanPoint_;
  Qt::KeyboardModifiers panModifiers_ = Qt::NoModifier;
  QSet<QString> selectedMarkerKeys_;
  bool pendingBackgroundPress_ = false;
  QPoint backgroundPressPoint_;
  Qt::KeyboardModifiers backgroundPressModifiers_ = Qt::NoModifier;
  bool marqueeSelecting_ = false;
  QRect marqueeSelectionRect_;
  QSet<QString> marqueeAnchorSelectionKeys_;
  QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>
      keyframeMarkers_;
  QVector<int> selectedMarkerFrameSortedIndices_;
  QVector<int> selectedLayerMarkerFrameSortedIndices_;
  QVector<int> normalMarkerFrameSortedIndices_;
  QVector<int> keyframeCountsByTrack_;
  QVector<QVector<int>> markerIndicesByTrack_;
  QSet<int> selectedMarkerTracks_;
  QSet<int> selectedKeyframeTracks_;
  QVector<KeyframeAreaVisual> keyframeAreaCache_;
  QVector<QPair<int, int>> audioAutomationPairs_;
  double keyframeAreaCachePpf_ = -1.0;
  double keyframeAreaCacheXOffset_ = 0.0;
  double keyframeAreaCacheYOffset_ = 0.0;
  bool keyframeAreaCacheValid_ = false;
  QString hoverToolTipText_;
  ArtifactTimelineTrackPainterView::PropertyChannelFilter propertyChannelFilter_ = ArtifactTimelineTrackPainterView::PropertyChannelFilter::All;
  QSet<QString> selectedPropertyPaths_;
  bool selectionSyncDirty_ = true;
  const ArtifactAbstractComposition *lastSyncedComposition_ = nullptr;
  QSet<LayerID> lastSyncedSelectedLayerIds_;
  QVector<TimelineRowDescriptor> lastSyncedTrackRows_;

  // Scrub preview tool state
  ToolType activeTool_ = ToolType::Selection;
  bool scrubDragging_ = false;
  bool draggingCompositionMarker_ = false;
  int dragCompositionMarkerIndex_ = -1;
  int64_t dragCompositionMarkerOrigFrame_ = 0;
  bool draggingLayerMarker_ = false;
  int dragLayerMarkerIndex_ = -1;
  int64_t dragLayerMarkerOrigFrame_ = 0;
  LayerID dragLayerMarkerLayerId_;
  double scrubLastFrame_ = 0.0;
  ArtifactCore::EventBus eventBus_ = ArtifactCore::globalEventBus();
  std::vector<ArtifactCore::EventBus::Subscription> eventBusSubscriptions_;

  void rebuildTrackTopCache();
  void rebuildClipCaches();
  void rebuildMarkerCaches();
  int nearestMarkerIndexForFrame(const double frame) const;
  // paint と mouse 系で共有する validated area cache。
  // 入力は pixelsPerFrame_/horizontalOffset_/verticalOffset_ のみで、
  // marker 変更時は rebuildMarkerCaches()/rebuildTrackTopCache() が
  // keyframeAreaCacheValid_ を落とす。結果は collect 直呼びと同一。
  const QVector<KeyframeAreaVisual> &ensureKeyframeAreaCache() {
    const double ppf = pixelsPerFrame_;
    const double xOffset = horizontalOffset_;
    const double yOffset = verticalOffset_;
    if (!keyframeAreaCacheValid_ || keyframeAreaCachePpf_ != ppf ||
        keyframeAreaCacheXOffset_ != xOffset ||
        keyframeAreaCacheYOffset_ != yOffset) {
      keyframeAreaCache_ = collectKeyframeAreas(keyframeMarkers_, trackHeights_,
                                                trackTops_, ppf, xOffset, yOffset);
      keyframeAreaCachePpf_ = ppf;
      keyframeAreaCacheXOffset_ = xOffset;
      keyframeAreaCacheYOffset_ = yOffset;
      keyframeAreaCacheValid_ = true;
    }
    return keyframeAreaCache_;
  }
};

ArtifactTimelineTrackPainterView::Impl::Impl() {
  trackHeights_.resize(kMinTrackCount);
  trackHeights_.fill(kDefaultTrackHeight);
  rebuildTrackTopCache();

  if (auto *app = Artifact::ApplicationService::instance()) {
    if (auto *toolService = app->toolService()) {
      activeTool_ = toolService->activeTool();
    }
  }

  eventBusSubscriptions_.push_back(
      eventBus_.subscribe<ToolChangedEvent>([this](const ToolChangedEvent &event) {
        activeTool_ = event.toolType;
        if (event.toolType != ToolType::ScrubPreview && scrubDragging_) {
          scrubDragging_ = false;
        }
      }));
}

ArtifactTimelineTrackPainterView::Impl::~Impl() = default;

void ArtifactTimelineTrackPainterView::clipSelected(
    const QString &clipId, const LayerID &layerId) {
  ArtifactCore::globalEventBus().publish<TimelineLayerSelectionRequestedEvent>(
      TimelineLayerSelectionRequestedEvent{clipId, layerId.toString()});
}

void ArtifactTimelineTrackPainterView::clipMoved(
    const QString &clipId, const double startFrame) {
  ArtifactCore::globalEventBus().publish<TimelineClipMoveRequestedEvent>(
      TimelineClipMoveRequestedEvent{clipId, startFrame});
}

void ArtifactTimelineTrackPainterView::clipResized(
    const QString &clipId, const double startFrame, const double durationFrame) {
  ArtifactCore::globalEventBus().publish<TimelineClipResizeRequestedEvent>(
      TimelineClipResizeRequestedEvent{clipId, startFrame, durationFrame});
}

void ArtifactTimelineTrackPainterView::clipSlid(
    const QString &clipId, const double startFrame) {
  ArtifactCore::globalEventBus().publish<TimelineClipSlideRequestedEvent>(
      TimelineClipSlideRequestedEvent{clipId, startFrame});
}

void ArtifactTimelineTrackPainterView::keyframeMoveRequested(
    const LayerID &layerId, const QString &propertyPath, const qint64 fromFrame,
    const qint64 toFrame) {
  ArtifactCore::globalEventBus().publish<TimelineKeyframeMoveRequestedEvent>(
      TimelineKeyframeMoveRequestedEvent{layerId.toString(), propertyPath,
                                         fromFrame, toFrame});
}

void ArtifactTimelineTrackPainterView::timelineDebugMessage(const QString &message) {
  ArtifactCore::globalEventBus().publish<TimelineDebugMessageEvent>(
      TimelineDebugMessageEvent{message});
}

void ArtifactTimelineTrackPainterView::keyframeSelectionChanged(
    const int selectedCount) {
  ArtifactCore::globalEventBus().publish<TimelineKeyframeSelectionChangedEvent>(
      TimelineKeyframeSelectionChangedEvent{selectedCount});
}

void ArtifactTimelineTrackPainterView::Impl::rebuildTrackTopCache() {
  trackTops_.resize(trackHeights_.size());
  int currentY = 0;
  for (int i = 0; i < trackHeights_.size(); ++i) {
    trackTops_[i] = currentY;
    currentY += trackHeights_[i] + kTrackSpacing;
  }
  keyframeAreaCacheValid_ = false;
  rebuildClipCaches();
}

void ArtifactTimelineTrackPainterView::Impl::rebuildClipCaches() {
  clipIndicesByTrack_.clear();
  clipIndicesByTrack_.resize(trackHeights_.size());
  for (int i = 0; i < clips_.size(); ++i) {
    const int trackIndex = clips_[i].trackIndex;
    if (trackIndex >= 0 && trackIndex < clipIndicesByTrack_.size()) {
      clipIndicesByTrack_[trackIndex].push_back(i);
    }
  }
}

void ArtifactTimelineTrackPainterView::Impl::rebuildMarkerCaches() {
  keyframeAreaCacheValid_ = false;
  keyframeCountsByTrack_.resize(trackHeights_.size());
  keyframeCountsByTrack_.fill(0);
  selectedMarkerFrameSortedIndices_.clear();
  selectedLayerMarkerFrameSortedIndices_.clear();
  normalMarkerFrameSortedIndices_.clear();
  selectedMarkerTracks_.clear();
  selectedKeyframeTracks_.clear();
  markerIndicesByTrack_.clear();
  markerIndicesByTrack_.resize(trackHeights_.size());

  for (int i = 0; i < keyframeMarkers_.size(); ++i) {
    const auto &marker = keyframeMarkers_[i];
    if (marker.trackIndex >= 0 && marker.trackIndex < keyframeCountsByTrack_.size()) {
      ++keyframeCountsByTrack_[marker.trackIndex];
      markerIndicesByTrack_[marker.trackIndex].push_back(i);
    }
    if (marker.selected) {
      selectedKeyframeTracks_.insert(marker.trackIndex);
      selectedMarkerFrameSortedIndices_.push_back(i);
    } else if (marker.selectedLayer) {
      selectedLayerMarkerFrameSortedIndices_.push_back(i);
    } else {
      normalMarkerFrameSortedIndices_.push_back(i);
    }
    if (marker.selectedLayer) {
      selectedMarkerTracks_.insert(marker.trackIndex);
    }
  }

  auto sortByFrame = [this](QVector<int> &indices) {
    std::sort(indices.begin(), indices.end(), [this](const int lhs, const int rhs) {
      const auto &left = keyframeMarkers_[lhs];
      const auto &right = keyframeMarkers_[rhs];
      if (left.frame != right.frame) {
        return left.frame < right.frame;
      }
      return lhs < rhs;
    });
  };
  sortByFrame(selectedMarkerFrameSortedIndices_);
  sortByFrame(selectedLayerMarkerFrameSortedIndices_);
  sortByFrame(normalMarkerFrameSortedIndices_);

  QVector<int> audioAutomationMarkerIndices;
  audioAutomationMarkerIndices.reserve(keyframeMarkers_.size());
  for (int i = 0; i < keyframeMarkers_.size(); ++i) {
    const QString &path = keyframeMarkers_[i].propertyPath;
    if (path == QStringLiteral("audio.volume") ||
        path == QStringLiteral("audio.pan") ||
        path == QStringLiteral("audio.clipGainDb")) {
      audioAutomationMarkerIndices.push_back(i);
    }
  }
  std::sort(audioAutomationMarkerIndices.begin(),
            audioAutomationMarkerIndices.end(), [this](const int lhs,
                                                       const int rhs) {
    const auto &left = keyframeMarkers_[lhs];
    const auto &right = keyframeMarkers_[rhs];
    if (left.trackIndex != right.trackIndex) {
      return left.trackIndex < right.trackIndex;
    }
    if (left.layerId != right.layerId) {
      return left.layerId.toString() < right.layerId.toString();
    }
    if (left.propertyPath != right.propertyPath) {
      return left.propertyPath < right.propertyPath;
    }
    return left.frame < right.frame;
  });
  audioAutomationPairs_.clear();
  audioAutomationPairs_.reserve(audioAutomationMarkerIndices.size());
  for (int i = 1; i < audioAutomationMarkerIndices.size(); ++i) {
    const int fromIndex = audioAutomationMarkerIndices[i - 1];
    const int toIndex = audioAutomationMarkerIndices[i];
    const auto &from = keyframeMarkers_[fromIndex];
    const auto &to = keyframeMarkers_[toIndex];
    if (from.trackIndex == to.trackIndex && from.layerId == to.layerId &&
        from.propertyPath == to.propertyPath && from.frame < to.frame) {
      audioAutomationPairs_.push_back(qMakePair(fromIndex, toIndex));
    }
  }
}

int ArtifactTimelineTrackPainterView::Impl::nearestMarkerIndexForFrame(
    const double frame) const {
  if (const int selected = nearestMarkerIndexByFrameOrder(
          keyframeMarkers_, selectedMarkerFrameSortedIndices_, frame);
      selected >= 0) {
    return selected;
  }
  if (const int selectedLayer = nearestMarkerIndexByFrameOrder(
          keyframeMarkers_, selectedLayerMarkerFrameSortedIndices_, frame);
      selectedLayer >= 0) {
    return selectedLayer;
  }
  return nearestMarkerIndexByFrameOrder(keyframeMarkers_,
                                        normalMarkerFrameSortedIndices_, frame);
}

ArtifactTimelineTrackPainterView::ArtifactTimelineTrackPainterView(
    QWidget *parent)
    : QWidget(parent), impl_(new Impl()) {
  setAcceptDrops(true);
  setMouseTracking(true);
  setAutoFillBackground(false);
  setAttribute(Qt::WA_OpaquePaintEvent, true);
  setAttribute(Qt::WA_StaticContents, true);
  setAttribute(Qt::WA_NoSystemBackground, true);
  setFocusPolicy(Qt::StrongFocus);
}

ArtifactTimelineTrackPainterView::~ArtifactTimelineTrackPainterView() {
  delete impl_;
}

void ArtifactTimelineTrackPainterView::setDurationFrames(const double frames) {
  const double sanitized = clampDurationFrames(frames);
  if (std::abs(impl_->durationFrames_ - sanitized) < 0.0001) {
    return;
  }
  impl_->durationFrames_ = sanitized;
  const double maxFrame = std::max(0.0, sanitized - 1.0);
  if (impl_->currentFrame_ > maxFrame) {
    impl_->currentFrame_ = maxFrame;
  }
  update();
}

double ArtifactTimelineTrackPainterView::durationFrames() const {
  return impl_->durationFrames_;
}

void ArtifactTimelineTrackPainterView::setGraphEditorToggleCallback(
    std::function<void()> callback) {
  impl_->graphEditorToggleCallback_ = callback;
}

void ArtifactTimelineTrackPainterView::setCurrentFrame(const double frame) {
  const double safeFrame = std::isfinite(frame) ? frame : impl_->currentFrame_;
  const double sanitized =
      std::clamp(safeFrame, 0.0,
                 std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)));
  if (std::abs(impl_->currentFrame_ - sanitized) < 0.0001) {
    return;
  }
  const double oldFrame = impl_->currentFrame_;
  const int oldNearestMarkerIndex = impl_->nearestMarkerIndexForFrame(oldFrame);
  impl_->currentFrame_ = sanitized;
  const int newNearestMarkerIndex =
      impl_->nearestMarkerIndexForFrame(impl_->currentFrame_);
  const double oldX =
      oldFrame * impl_->pixelsPerFrame_ - impl_->horizontalOffset_;
  const double newX =
      impl_->currentFrame_ * impl_->pixelsPerFrame_ - impl_->horizontalOffset_;
  QRect dirtyRect =
      QRect(static_cast<int>(std::floor(std::min(oldX, newX))) - 10, 0,
            static_cast<int>(std::ceil(std::abs(newX - oldX))) + 20, height());
  auto addMarkerDirty = [this, &dirtyRect](const int markerIndex) {
    if (markerIndex < 0 || markerIndex >= impl_->keyframeMarkers_.size()) {
      return;
    }
    const QRectF markerRect = markerHitRectFor(
        impl_->keyframeMarkers_[markerIndex], impl_->trackHeights_,
        impl_->trackTops_, impl_->pixelsPerFrame_, impl_->horizontalOffset_,
        impl_->verticalOffset_);
    if (markerRect.isValid()) {
      dirtyRect = dirtyRect.united(
          markerRect.adjusted(-8.0, -8.0, 8.0, 8.0).toAlignedRect());
    }
  };
  if (oldNearestMarkerIndex != newNearestMarkerIndex) {
    addMarkerDirty(oldNearestMarkerIndex);
    addMarkerDirty(newNearestMarkerIndex);
  }
  update(dirtyRect);
}

double ArtifactTimelineTrackPainterView::currentFrame() const {
  return impl_->currentFrame_;
}

void ArtifactTimelineTrackPainterView::setPixelsPerFrame(const double value) {
  const double sanitized = clampPixelsPerFrame(value);
  if (std::abs(impl_->pixelsPerFrame_ - sanitized) < 0.0001) {
    return;
  }
  impl_->pixelsPerFrame_ = sanitized;
  update();
}

double ArtifactTimelineTrackPainterView::pixelsPerFrame() const {
  return impl_->pixelsPerFrame_;
}

void ArtifactTimelineTrackPainterView::setClipBarStyle(
    const ClipBarStyle style) {
  if (impl_->clipBarStyle_ == style) {
    return;
  }
  impl_->clipBarStyle_ = style;
  update();
}

ArtifactTimelineTrackPainterView::ClipBarStyle
ArtifactTimelineTrackPainterView::clipBarStyle() const {
  return impl_->clipBarStyle_;
}

void ArtifactTimelineTrackPainterView::setHorizontalOffset(const double value) {
  const double safeValue = std::isfinite(value) ? value : 0.0;
  const double clamped = clampTimelineHorizontalOffset(
      this, impl_->durationFrames_, impl_->pixelsPerFrame_, safeValue);
  if (std::abs(impl_->horizontalOffset_ - clamped) < 0.0001) {
    return;
  }
  impl_->horizontalOffset_ = clamped;
  update();
}

double ArtifactTimelineTrackPainterView::horizontalOffset() const {
  return impl_->horizontalOffset_;
}

void ArtifactTimelineTrackPainterView::setVerticalOffset(const double value) {
  const double safeValue = std::isfinite(value) ? value : 0.0;
  const double maxOffset = std::max(
      0.0, static_cast<double>(totalTrackContentHeight(impl_->trackHeights_) -
                               height()));
  const double clamped = std::clamp(safeValue, 0.0, maxOffset);
  if (std::abs(impl_->verticalOffset_ - clamped) < 0.0001) {
    return;
  }
  impl_->verticalOffset_ = clamped;
  ArtifactCore::globalEventBus().publish<TimelineVerticalScrollEvent>(
      {impl_->verticalOffset_, QStringLiteral("TrackPainterView")});
  update();
}

double ArtifactTimelineTrackPainterView::verticalOffset() const {
  return impl_->verticalOffset_;
}

void ArtifactTimelineTrackPainterView::setKeyframeContext(
    const LayerID &layerId, const QString &propertyPath) {
  const QString trimmedPath = propertyPath.trimmed();
  if (impl_->contextLayerId_ == layerId &&
      impl_->contextPropertyPath_ == trimmedPath) {
    return;
  }
  impl_->contextLayerId_ = layerId;
  impl_->contextPropertyPath_ = trimmedPath;
}

void ArtifactTimelineTrackPainterView::setPropertyChannelFilter(
    const PropertyChannelFilter filter) {
  if (impl_->propertyChannelFilter_ == filter) return;
  impl_->propertyChannelFilter_ = filter;
  impl_->lastSyncedComposition_ = nullptr;
  touchTimelineVisuals();
  update();
}

ArtifactTimelineTrackPainterView::PropertyChannelFilter
ArtifactTimelineTrackPainterView::propertyChannelFilter() const {
  return impl_->propertyChannelFilter_;
}

void ArtifactTimelineTrackPainterView::setSelectedPropertyPaths(
    const QSet<QString>& propertyPaths) {
  if (impl_->selectedPropertyPaths_ == propertyPaths) return;
  impl_->selectedPropertyPaths_ = propertyPaths;
  impl_->lastSyncedComposition_ = nullptr;
  touchTimelineVisuals();
  update();
}

QSet<QString> ArtifactTimelineTrackPainterView::selectedPropertyPaths() const {
  return impl_->selectedPropertyPaths_;
}

void ArtifactTimelineTrackPainterView::setTrackCount(const int count) {
  const int sanitized = std::max(kMinTrackCount, count);
  if (impl_->trackHeights_.size() == sanitized) {
    setVerticalOffset(impl_->verticalOffset_);
    return;
  }
  impl_->selectionSyncDirty_ = true;
  touchTimelineVisuals();
  const int oldSize = impl_->trackHeights_.size();
  impl_->trackHeights_.resize(sanitized);
  for (int i = oldSize; i < sanitized; ++i) {
    impl_->trackHeights_[i] = kDefaultTrackHeight;
  }
  impl_->rebuildTrackTopCache();
  impl_->rebuildMarkerCaches();
  updateGeometry();
  setVerticalOffset(impl_->verticalOffset_);
  update();
}

int ArtifactTimelineTrackPainterView::trackCount() const {
  return impl_->trackHeights_.size();
}

void ArtifactTimelineTrackPainterView::setTrackHeights(
    const QVector<int> &heights) {
  const int sanitizedCount =
      std::max(kMinTrackCount, static_cast<int>(heights.size()));
  bool changed = (impl_->trackHeights_.size() != sanitizedCount);
  if (!changed) {
    for (int i = 0; i < sanitizedCount; ++i) {
      const int value =
          std::max(16, static_cast<int>(heights.value(i, kDefaultTrackHeight)));
      if (impl_->trackHeights_[i] != value) {
        changed = true;
        break;
      }
    }
  }
  if (!changed) {
    return;
  }

  impl_->selectionSyncDirty_ = true;
  touchTimelineVisuals();
  impl_->trackHeights_.resize(sanitizedCount);
  for (int i = 0; i < sanitizedCount; ++i) {
    impl_->trackHeights_[i] =
        std::max(16, static_cast<int>(heights.value(i, kDefaultTrackHeight)));
  }
  impl_->rebuildTrackTopCache();
  impl_->rebuildMarkerCaches();
  updateGeometry();
  setVerticalOffset(impl_->verticalOffset_);
  update();
}

void ArtifactTimelineTrackPainterView::setTrackHeight(const int trackIndex,
                                                      const int height) {
  if (trackIndex < 0 || trackIndex >= impl_->trackHeights_.size()) {
    return;
  }
  const int sanitized = std::max(16, height);
  if (impl_->trackHeights_[trackIndex] == sanitized) {
    return;
  }
  impl_->selectionSyncDirty_ = true;
  touchTimelineVisuals();
  impl_->trackHeights_[trackIndex] = sanitized;
  impl_->rebuildTrackTopCache();
  impl_->rebuildMarkerCaches();
  updateGeometry();
  update();
}

int ArtifactTimelineTrackPainterView::trackHeight(const int trackIndex) const {
  if (trackIndex < 0 || trackIndex >= impl_->trackHeights_.size()) {
    return kDefaultTrackHeight;
  }
  return impl_->trackHeights_[trackIndex];
}

void ArtifactTimelineTrackPainterView::clearClips() {
  if (impl_->clips_.isEmpty()) {
    return;
  }
  impl_->clips_.clear();
  impl_->rebuildClipCaches();
  impl_->selectionSyncDirty_ = true;
  touchTimelineVisuals();
  update();
}

void ArtifactTimelineTrackPainterView::setClips(
    const QVector<TrackClipVisual> &clips) {
  if (sameVisualList(impl_->clips_, clips, sameTrackClipVisual)) {
    return;
  }
  impl_->clips_ = clips;
  impl_->rebuildClipCaches();
  impl_->selectionSyncDirty_ = true;
  touchTimelineVisuals();
  update();
}

void ArtifactTimelineTrackPainterView::setKeyframeMarkers(
    const QVector<KeyframeMarkerVisual> &markers) {
  if (sameVisualList(impl_->keyframeMarkers_, markers,
                     sameKeyframeMarkerVisual)) {
    impl_->selectionSyncDirty_ = false;
    if (reconcileMarkerSelection(impl_->keyframeMarkers_,
                                 impl_->selectedMarkerKeys_)) {
      impl_->rebuildMarkerCaches();
      touchTimelineVisuals();
      keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
      update();
    }
    return;
  }
  impl_->keyframeMarkers_ = markers;
  impl_->rebuildMarkerCaches();
  touchTimelineVisuals();
  const bool selectionChanged =
      reconcileMarkerSelection(impl_->keyframeMarkers_, impl_->selectedMarkerKeys_);
  impl_->selectionSyncDirty_ = false;
  if (selectionChanged) {
    keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
  }
  update();
}

void ArtifactTimelineTrackPainterView::setCompositionMarkers(
    const QVector<CompositionMarkerVisual>& markers) {
  impl_->compositionMarkers_ = markers;
  touchTimelineVisuals();
  update();
}

QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>
ArtifactTimelineTrackPainterView::keyframeMarkers() const {
  return impl_->keyframeMarkers_;
}

const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>&
ArtifactTimelineTrackPainterView::keyframeMarkersView() const {
  return impl_->keyframeMarkers_;
}

const QVector<ArtifactTimelineTrackPainterView::CompositionMarkerVisual>&
ArtifactTimelineTrackPainterView::compositionMarkersView() const {
  return impl_->compositionMarkers_;
}

void ArtifactTimelineTrackPainterView::setLayerMarkers(
    const QVector<LayerMarkerVisual>& markers) {
  impl_->layerMarkers_ = markers;
  touchTimelineVisuals();
  update();
}

const QVector<ArtifactTimelineTrackPainterView::LayerMarkerVisual>&
ArtifactTimelineTrackPainterView::layerMarkersView() const {
  return impl_->layerMarkers_;
}

quint64 ArtifactTimelineTrackPainterView::timelineVisualRevision() const {
  return impl_ ? impl_->visualRevision_ : 0;
}

bool ArtifactTimelineTrackPainterView::isInteracting() const {
  if (!impl_) {
    return false;
  }
  return impl_->dragMode_ != DragMode::None || impl_->panning_ ||
         impl_->scrubDragging_ || impl_->draggingHandle_ ||
         impl_->draggingMarker_ || impl_->marqueeSelecting_;
}

bool ArtifactTimelineTrackPainterView::activeDragClip(
    TrackClipVisual& visual) const {
  if (!impl_ || impl_->dragMode_ == DragMode::None ||
      impl_->dragClipIndex_ < 0 || impl_->dragClipIndex_ >= impl_->clips_.size()) {
    return false;
  }
  visual = impl_->clips_[impl_->dragClipIndex_];
  return true;
}

bool ArtifactTimelineTrackPainterView::isKeyframeEditing() const {
  return impl_ && (impl_->draggingMarker_ || impl_->dragAreaIndex_ >= 0 ||
                   impl_->dragHandleMarkerIndex_ >= 0);
}

void ArtifactTimelineTrackPainterView::touchTimelineVisuals() {
  if (impl_) {
    ++impl_->visualRevision_;
  }
}

QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>
ArtifactTimelineTrackPainterView::selectedKeyframeMarkers() const {
  QVector<KeyframeMarkerVisual> selected;
  for (const auto &marker : impl_->keyframeMarkers_) {
    if (marker.selected) {
      selected.push_back(marker);
    }
  }
  return selected;
}

bool ArtifactTimelineTrackPainterView::reverseSelectedKeyframeMarkers() {
  if (!impl_) {
    return false;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return false;
  }

  QVector<KeyframeMarkerVisual> targets = selectedKeyframeMarkers();
  if (targets.isEmpty() && impl_->hoverMarkerIndex_ >= 0 &&
      impl_->hoverMarkerIndex_ < impl_->keyframeMarkers_.size()) {
    targets.push_back(impl_->keyframeMarkers_[impl_->hoverMarkerIndex_]);
  }
  if (targets.isEmpty()) {
    return false;
  }

  const auto refs = collectPropertyRefsFromMarkers(targets);
  const auto beforeSnapshots =
      captureKeyframePropertySnapshots(composition, refs);
  const QSet<QString> beforeSelectionKeys = impl_->selectedMarkerKeys_;

  KeyframeRangeTransformOptions options;
  options.kind = KeyframeRangeTransformKind::Reverse;
  QSet<QString> nextSelectionKeys;
  int affectedCount = 0;
  const bool changed = applySelectedKeyframeRangeTransform(
      composition, targets, options, &nextSelectionKeys, &affectedCount);
  if (!changed) {
    return false;
  }

  const auto afterSnapshots =
      captureKeyframePropertySnapshots(composition, refs);
  if (auto *mgr = UndoManager::instance()) {
    QPointer<ArtifactTimelineTrackPainterView> self(this);
    const QSet<QString> afterSelectionKeys = nextSelectionKeys;
    if (!pushTimelineKeyframeSnapshotWithRollback(
            mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
        QStringLiteral("Reverse Selected Keyframes"),
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, afterSnapshots, afterSelectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, afterSnapshots);
          if (!self) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          self->syncSelectionState(composition, selectionManager,
                                   self->impl_->trackRows_, true);
          self->setSelectedKeyframeKeys(afterSelectionKeys);
          return applied;
        }},
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, beforeSnapshots, beforeSelectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, beforeSnapshots);
          if (!self) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          self->syncSelectionState(composition, selectionManager,
                                   self->impl_->trackRows_, true);
          self->setSelectedKeyframeKeys(beforeSelectionKeys);
          return applied;
        }}), composition, beforeSnapshots)) {
      impl_->selectedMarkerKeys_ = beforeSelectionKeys;
      syncSelectionState(composition, nullptr, impl_->trackRows_, true);
      return false;
    }
  }

  impl_->selectedMarkerKeys_ = std::move(nextSelectionKeys);
  ArtifactLayerSelectionManager *selectionManager = nullptr;
  if (auto *app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }
  syncSelectionState(composition, selectionManager, impl_->trackRows_, true);
  timelineDebugMessage(
      QStringLiteral("Reversed %1 %2")
          .arg(affectedCount)
          .arg(formatKeyframeNoun(affectedCount)));
  update();
  return true;
}

namespace {
void restorePropertyKeyframesLocalForWidget(
    const ArtifactCore::AbstractPropertyPtr &property,
    const std::vector<ArtifactCore::KeyFrame> &keyframes) {
  if (!property) return;
  property->clearKeyFrames();
  for (const auto &keyframe : keyframes) {
    property->addKeyFrame(keyframe.time, keyframe.value, keyframe.interpolation,
                          keyframe.cp1_x, keyframe.cp1_y, keyframe.cp2_x,
                          keyframe.cp2_y, keyframe.roving);
    property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
  }
}

QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>
collectAllKeyframeMarkersForLayers(
    const QVector<ArtifactAbstractLayerPtr> &layers) {
  QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> markers;
  for (const auto &layer : layers) {
    if (!layer) {
      continue;
    }
    for (const auto &group : layer->getLayerPropertyGroups()) {
      if (ArtifactTimelineKeyframeModel::shouldHideTimelinePropertyGroup(group)) {
        continue;
      }
      for (const auto &property : group.sortedProperties()) {
        if (!property || !property->isAnimatable()) {
          continue;
        }
        const auto keyframes = property->getKeyFrames();
        for (const auto &keyframe : keyframes) {
          ArtifactTimelineTrackPainterView::KeyframeMarkerVisual marker;
          marker.layerId = layer->id();
          marker.soft = keyframe.soft;
          marker.propertyPath = property->getName();
          marker.frame = static_cast<double>(
              keyframe.time.rescaledTo(keyframe.time.scale()));
          marker.value = keyframe.value;
          marker.interpolation = keyframe.interpolation;
          marker.anchor = keyframe.anchor;
          marker.roving = keyframe.roving;
          markers.push_back(std::move(marker));
        }
      }
    }
    const QJsonObject deformation = layer->deformation2DData();
    const QString deformationControlsKey =
        LayerAbstractUtilities::deformationControlsKey(
            deformation.value(QStringLiteral("mode")).toString());
    for (const QJsonValue& controlValue :
         deformation.value(deformationControlsKey).toArray()) {
      const QString id = controlValue.toObject().value(
          QStringLiteral("id")).toString();
      if (id.isEmpty()) continue;
      for (const QString& axis : {QStringLiteral("x"), QStringLiteral("y")}) {
        const QString path = QStringLiteral("deformation2D.%1.%2").arg(id, axis);
        const auto property = findLayerPropertyByPath(layer, path);
        if (!property || !property->isAnimatable()) continue;
        for (const auto& keyframe : property->getKeyFrames()) {
          ArtifactTimelineTrackPainterView::KeyframeMarkerVisual marker;
          marker.layerId = layer->id();
          marker.soft = keyframe.soft;
          marker.propertyPath = path;
          marker.frame = static_cast<double>(
              keyframe.time.rescaledTo(keyframe.time.scale()));
          marker.value = keyframe.value;
          marker.interpolation = keyframe.interpolation;
          marker.anchor = keyframe.anchor;
          marker.roving = keyframe.roving;
          markers.push_back(std::move(marker));
        }
      }
    }
  }
  return markers;
}

bool reverseAllKeyframeMarkersWithSelection(
    ArtifactTimelineTrackPainterView *self,
    const ArtifactCompositionPtr &composition,
    const QVector<ArtifactAbstractLayerPtr> &layers,
    const QVector<TimelineRowDescriptor> &trackRows,
    const QSet<QString> &beforeSelectionKeys,
    const QString &undoText,
    const QString &debugText) {
  if (!self || !composition || layers.isEmpty()) {
    return false;
  }

  const auto targets = collectAllKeyframeMarkersForLayers(layers);
  if (targets.isEmpty()) {
    return false;
  }

  const auto refs = collectPropertyRefsFromMarkers(targets);
  const auto beforeSnapshots =
      captureKeyframePropertySnapshots(composition, refs);

  KeyframeRangeTransformOptions options;
  options.kind = KeyframeRangeTransformKind::Reverse;
  QSet<QString> nextSelectionKeys;
  int affectedCount = 0;
  const bool changed = applySelectedKeyframeRangeTransform(
      composition, targets, options, &nextSelectionKeys, &affectedCount);
  if (!changed) {
    return false;
  }

  const auto afterSnapshots =
      captureKeyframePropertySnapshots(composition, refs);
  if (auto *mgr = UndoManager::instance()) {
    QPointer<ArtifactTimelineTrackPainterView> view(self);
    const QSet<QString> afterSelectionKeys = nextSelectionKeys;
    if (!pushTimelineKeyframeSnapshotWithRollback(
            mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
        undoText,
        TimelineKeyframeSnapshotCommand::Operation{
        [view, composition, afterSnapshots, afterSelectionKeys, trackRows]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, afterSnapshots);
          if (!view) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          view->syncSelectionState(composition, selectionManager, trackRows, true);
          view->setSelectedKeyframeKeys(afterSelectionKeys);
          return applied;
        }},
        TimelineKeyframeSnapshotCommand::Operation{
        [view, composition, beforeSnapshots, beforeSelectionKeys, trackRows]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, beforeSnapshots);
          if (!view) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          view->syncSelectionState(composition, selectionManager, trackRows, true);
          view->setSelectedKeyframeKeys(beforeSelectionKeys);
          return applied;
        }}), composition, beforeSnapshots)) {
      self->setSelectedKeyframeKeys(beforeSelectionKeys);
      return false;
    }
  }

  self->setSelectedKeyframeKeys(nextSelectionKeys);
  ArtifactLayerSelectionManager *selectionManager = nullptr;
  if (auto *app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }
  self->syncSelectionState(composition, selectionManager, trackRows, true);
  self->timelineDebugMessage(
      QStringLiteral("%1 %2 %3")
          .arg(debugText)
          .arg(affectedCount)
          .arg(formatKeyframeNoun(affectedCount)));
  self->update();
  return true;
}
} // namespace

bool ArtifactTimelineTrackPainterView::reverseAllKeyframesInCurrentLayer() {
  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return false;
  }

  ArtifactAbstractLayerPtr layer;
  if (auto *app = ArtifactApplicationManager::instance()) {
    if (auto *selection = app->layerSelectionManager()) {
      layer = selection->currentLayer();
    }
  }
  if (!layer) {
    return false;
  }

  return reverseAllKeyframeMarkersWithSelection(
      this, composition, QVector<ArtifactAbstractLayerPtr>{layer},
      impl_ ? impl_->trackRows_ : QVector<TimelineRowDescriptor>{},
      impl_ ? impl_->selectedMarkerKeys_ : QSet<QString>{},
      QStringLiteral("Reverse All Keyframes in Layer"),
      QStringLiteral("Reversed all keyframes in layer:"));
}

bool ArtifactTimelineTrackPainterView::reverseAllKeyframesInSelectedLayers() {
  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return false;
  }

  QVector<ArtifactAbstractLayerPtr> layers;
  if (auto *app = ArtifactApplicationManager::instance()) {
    if (auto *selection = app->layerSelectionManager()) {
      const auto selectedLayers = selection->selectedLayers();
      if (selectedLayers.isEmpty()) {
        if (auto currentLayer = selection->currentLayer()) {
          layers.push_back(currentLayer);
        }
      } else {
        if (auto currentLayer = selection->currentLayer();
            currentLayer && selectedLayers.contains(currentLayer)) {
          layers.push_back(currentLayer);
        }
        for (const auto &selectedLayer : selectedLayers) {
          if (!selectedLayer ||
              (!layers.isEmpty() && selectedLayer == layers.front())) {
            continue;
          }
          layers.push_back(selectedLayer);
        }
      }
    }
  }
  if (layers.isEmpty()) {
    return false;
  }

  return reverseAllKeyframeMarkersWithSelection(
      this, composition, layers,
      impl_ ? impl_->trackRows_ : QVector<TimelineRowDescriptor>{},
      impl_ ? impl_->selectedMarkerKeys_ : QSet<QString>{},
      QStringLiteral("Reverse All Keyframes in Selected Layers"),
      QStringLiteral("Reversed all keyframes in selected layers:"));
}

bool ArtifactTimelineTrackPainterView::reverseAllKeyframesInComposition() {
  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return false;
  }

  QVector<ArtifactAbstractLayerPtr> layers;
  const auto allLayers = composition->allLayer();
  layers.reserve(allLayers.size());
  for (const auto &layer : allLayers) {
    if (layer) {
      layers.push_back(layer);
    }
  }
  if (layers.isEmpty()) {
    return false;
  }

  return reverseAllKeyframeMarkersWithSelection(
      this, composition, layers,
      impl_ ? impl_->trackRows_ : QVector<TimelineRowDescriptor>{},
      impl_ ? impl_->selectedMarkerKeys_ : QSet<QString>{},
      QStringLiteral("Reverse All Keyframes in Composition"),
      QStringLiteral("Reversed all keyframes in composition:"));
}

ArtifactTimelineTrackPainterView::KeyframeMarkerVisual
ArtifactTimelineTrackPainterView::hoveredKeyframeMarker() const {
  if (!impl_ || impl_->hoverMarkerIndex_ < 0 ||
      impl_->hoverMarkerIndex_ >= impl_->keyframeMarkers_.size()) {
    return {};
  }
  return impl_->keyframeMarkers_[impl_->hoverMarkerIndex_];
}

void ArtifactTimelineTrackPainterView::selectAllKeyframeMarkers() {
  QSet<QString> selectedKeys;
  for (const auto &marker : impl_->keyframeMarkers_) {
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    selectedKeys.insert(
        keyframeSelectionKey(marker.layerId, marker.propertyPath, frame));
  }
  if (impl_->selectedMarkerKeys_ == selectedKeys) {
    return;
  }
  impl_->selectedMarkerKeys_ = std::move(selectedKeys);
  applyMarkerSelectionFlags(impl_->keyframeMarkers_,
                            impl_->selectedMarkerKeys_);
  impl_->rebuildMarkerCaches();
  keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
  update();
}

void ArtifactTimelineTrackPainterView::selectSamePropertyKeyframeMarkers() {
  if (!impl_) {
    return;
  }

  QVector<KeyframeMarkerVisual> seed = selectedKeyframeMarkers();
  if (seed.isEmpty() && impl_->hoverMarkerIndex_ >= 0 &&
      impl_->hoverMarkerIndex_ < impl_->keyframeMarkers_.size()) {
    seed.push_back(impl_->keyframeMarkers_[impl_->hoverMarkerIndex_]);
  }
  if (seed.isEmpty()) {
    return;
  }

  const QString propertyKey =
      QStringLiteral("%1|%2")
          .arg(seed.front().layerId.toString(), seed.front().propertyPath);
  QSet<QString> nextSelection;
  for (const auto &marker : impl_->keyframeMarkers_) {
    const QString markerKey =
        QStringLiteral("%1|%2")
            .arg(marker.layerId.toString(), marker.propertyPath);
    if (markerKey != propertyKey) {
      continue;
    }
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    nextSelection.insert(
        keyframeSelectionKey(marker.layerId, marker.propertyPath, frame));
  }

  if (nextSelection == impl_->selectedMarkerKeys_) {
    return;
  }
  impl_->selectedMarkerKeys_ = std::move(nextSelection);
  applyMarkerSelectionFlags(impl_->keyframeMarkers_,
                            impl_->selectedMarkerKeys_);
  impl_->rebuildMarkerCaches();
  keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
  update();
}

void ArtifactTimelineTrackPainterView::selectNeighborKeyframeMarkers() {
  if (!impl_) {
    return;
  }

  QVector<KeyframeMarkerVisual> seed = selectedKeyframeMarkers();
  if (seed.isEmpty() && impl_->hoverMarkerIndex_ >= 0 &&
      impl_->hoverMarkerIndex_ < impl_->keyframeMarkers_.size()) {
    seed.push_back(impl_->keyframeMarkers_[impl_->hoverMarkerIndex_]);
  }
  if (seed.isEmpty()) {
    return;
  }

  QSet<QString> nextSelection = impl_->selectedMarkerKeys_;
  const auto neighbors =
      neighborMarkersForSelection(impl_->keyframeMarkers_, impl_->selectedMarkerKeys_);
  for (const auto &marker : neighbors) {
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    nextSelection.insert(keyframeSelectionKey(marker.layerId, marker.propertyPath, frame));
  }

  if (nextSelection == impl_->selectedMarkerKeys_) {
    return;
  }
  impl_->selectedMarkerKeys_ = std::move(nextSelection);
  applyMarkerSelectionFlags(impl_->keyframeMarkers_,
                            impl_->selectedMarkerKeys_);
  impl_->rebuildMarkerCaches();
  keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
  update();
}

void ArtifactTimelineTrackPainterView::clearKeyframeSelection() {
  if (impl_->selectedMarkerKeys_.isEmpty()) {
    return;
  }
  impl_->selectedMarkerKeys_.clear();
  applyMarkerSelectionFlags(impl_->keyframeMarkers_,
                            impl_->selectedMarkerKeys_);
  impl_->rebuildMarkerCaches();
  keyframeSelectionChanged(0);
  update();
}

void ArtifactTimelineTrackPainterView::setSelectedKeyframeKeys(
    const QSet<QString> &selectedKeys) {
  if (!impl_) {
    return;
  }
  if (impl_->selectedMarkerKeys_ == selectedKeys) {
    return;
  }
  impl_->selectedMarkerKeys_ = selectedKeys;
  applyMarkerSelectionFlags(impl_->keyframeMarkers_,
                            impl_->selectedMarkerKeys_);
  impl_->rebuildMarkerCaches();
  keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
  update();
}

bool ArtifactTimelineTrackPainterView::deleteSelectedKeyframeMarkers() {
  if (!impl_) {
    return false;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return false;
  }

  QVector<KeyframeMarkerVisual> targets = selectedKeyframeMarkers();
  if (targets.isEmpty() && impl_->hoverMarkerIndex_ >= 0 &&
      impl_->hoverMarkerIndex_ < impl_->keyframeMarkers_.size()) {
    targets.push_back(impl_->keyframeMarkers_[impl_->hoverMarkerIndex_]);
  }
  if (targets.isEmpty()) {
    return false;
  }

  const auto refs = collectPropertyRefsFromMarkers(targets);
  const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
  const QSet<QString> beforeSelectionKeys = impl_->selectedMarkerKeys_;
  const int removedCount = static_cast<int>(targets.size());
  const bool changed = removeSelectedKeyframeMarkers(composition, targets);
  if (!changed) {
    return false;
  }

  const auto afterSnapshots = captureKeyframePropertySnapshots(composition, refs);
  const QSet<QString> afterSelectionKeys;
  if (auto *mgr = UndoManager::instance()) {
    QPointer<ArtifactTimelineTrackPainterView> self(this);
    if (!pushTimelineKeyframeSnapshotWithRollback(
            mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
        QStringLiteral("Delete Selected Keyframes"),
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, afterSnapshots, afterSelectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, afterSnapshots);
          if (!self) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          self->syncSelectionState(composition, selectionManager,
                                   self->impl_->trackRows_, true);
          self->setSelectedKeyframeKeys(afterSelectionKeys);
          return applied;
        }},
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, beforeSnapshots, beforeSelectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, beforeSnapshots);
          if (!self) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          self->syncSelectionState(composition, selectionManager,
                                   self->impl_->trackRows_, true);
          self->setSelectedKeyframeKeys(beforeSelectionKeys);
          return applied;
        }}), composition, beforeSnapshots)) {
      clearKeyframeSelection();
      return false;
    }
  }

  clearKeyframeSelection();
  timelineDebugMessage(
      QStringLiteral("Deleted %1 %2")
          .arg(removedCount)
          .arg(formatKeyframeNoun(removedCount)));
  update();
  return true;
}

bool ArtifactTimelineTrackPainterView::editSoftKeyframes(
    const QVector<KeyframeMarkerVisual>& targets,
    bool soft, bool discard, bool addMissing) {
  if (!impl_ || targets.isEmpty()) return false;
  ArtifactCompositionPtr composition;
  if (auto* service = ArtifactProjectService::instance()) {
    composition = service->currentComposition().lock();
  }
  if (!composition) return false;
  auto refs = collectPropertyRefsFromMarkers(targets);
  refs.erase(std::remove_if(refs.begin(), refs.end(), [&composition](const auto& ref) {
    const auto layer = composition->layerById(ref.layerId);
    return !layer || layer->isLocked();
  }), refs.end());
  const auto before = captureKeyframePropertySnapshots(composition, refs);
  auto after = before;
  const QSet<QString> beforeSelection = impl_->selectedMarkerKeys_;
  QSet<QString> afterSelection = beforeSelection;
  bool changed = false;
  for (const auto& marker : targets) {
    const auto layer = composition->layerById(marker.layerId);
    if (!layer || layer->isLocked()) continue;
    const auto property = findLayerPropertyByPath(layer, marker.propertyPath);
    if (!property || !property->isAnimatable()) continue;
    const RationalTime time(static_cast<qint64>(std::llround(marker.frame)),
                            timelineFrameRateScale(composition));
    for (auto& snapshot : after) {
      if (snapshot.layerId != marker.layerId ||
          snapshot.propertyPath != marker.propertyPath) continue;
      auto key = std::find_if(snapshot.keyframes.begin(), snapshot.keyframes.end(),
          [&time](const auto& value) { return value.time == time; });
      if (addMissing) {
        // Adding a provisional key must never replace an existing final key.
        if (key != snapshot.keyframes.end()) continue;
        ArtifactCore::KeyFrame added;
        added.time = time;
        added.value = property->interpolateValue(time);
        if (!added.value.isValid()) added.value = property->getValue();
        added.soft = true;
        snapshot.keyframes.push_back(added);
        changed = true;
      } else if (key != snapshot.keyframes.end()) {
        if (discard) {
          if (!key->soft) continue;
          snapshot.keyframes.erase(key);
          afterSelection.remove(keyframeSelectionKey(marker.layerId, marker.propertyPath,
              static_cast<qint64>(std::llround(marker.frame))));
          changed = true;
        } else if (key->soft != soft) {
          key->soft = soft;
          changed = true;
        }
      }
    }
  }
  if (!changed) return false;
  QPointer<ArtifactTimelineTrackPainterView> self(this);
  const auto refresh = [self, composition](const QSet<QString>& selection) {
    if (self) {
      ArtifactLayerSelectionManager* selectionManager = nullptr;
      if (auto* app = ArtifactApplicationManager::instance()) {
        selectionManager = app->layerSelectionManager();
      }
      self->syncSelectionState(composition, selectionManager,
                               self->impl_->trackRows_, true);
      self->setSelectedKeyframeKeys(selection);
    }
  };
  const auto restore = [composition, refresh](const auto& snapshots,
                                              const QSet<QString>& selection) {
    const bool applied = applyKeyframePropertySnapshots(composition, snapshots);
    refresh(selection);
    return applied;
  };
  if (auto* manager = UndoManager::instance()) {
    const QString label = addMissing ? QStringLiteral("Add Soft Keyframe")
        : discard ? QStringLiteral("Discard Soft Keyframes")
        : soft ? QStringLiteral("Mark Soft Keyframes")
               : QStringLiteral("Confirm Soft Keyframes");
    if (!pushTimelineKeyframeSnapshotWithRollback(
            manager, std::make_unique<TimelineKeyframeSnapshotCommand>(label,
                [restore, after, afterSelection]() { return restore(after, afterSelection); },
                [restore, before, beforeSelection]() { return restore(before, beforeSelection); }),
            composition, before)) {
      restore(before, beforeSelection);
      return false;
    }
  } else if (!restore(after, afterSelection)) {
    restore(before, beforeSelection);
    return false;
  }
  refresh(afterSelection);
  return true;
}

bool ArtifactTimelineTrackPainterView::setSelectedKeyframeAnchor(
    ArtifactCore::KeyFrame::Anchor anchor) {
  if (!impl_) {
    return false;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return false;
  }

  QVector<KeyframeMarkerVisual> targets = selectedKeyframeMarkers();
  if (targets.isEmpty() && impl_->hoverMarkerIndex_ >= 0 &&
      impl_->hoverMarkerIndex_ < impl_->keyframeMarkers_.size()) {
    targets.push_back(impl_->keyframeMarkers_[impl_->hoverMarkerIndex_]);
  }
  if (targets.isEmpty()) {
    return false;
  }

  const auto refs = collectPropertyRefsFromMarkers(targets);
  const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
  const QSet<QString> beforeSelectionKeys = impl_->selectedMarkerKeys_;
  int applied = 0;
  for (const auto &marker : targets) {
    const auto layer = composition->layerById(marker.layerId);
    if (!layer) {
      continue;
    }
    const auto property = findLayerPropertyByPath(layer, marker.propertyPath);
    if (!property || !property->isAnimatable()) {
      continue;
    }
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    const RationalTime time(frame, std::max<qint64>(1, static_cast<qint64>(timelineFrameRateScale(composition))));
    if (!property->hasKeyFrameAt(time)) {
      continue;
    }
    property->setKeyFrameAnchorAt(time, anchor);
    ++applied;
  }

  if (applied > 0) {
    const auto afterSnapshots = captureKeyframePropertySnapshots(composition, refs);
    if (auto *mgr = UndoManager::instance()) {
      QPointer<ArtifactTimelineTrackPainterView> self(this);
      if (!pushTimelineKeyframeSnapshotWithRollback(
              mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
          QStringLiteral("Set Keyframe Anchor"),
          TimelineKeyframeSnapshotCommand::Operation{
          [self, composition, afterSnapshots, beforeSelectionKeys]() {
            const bool applied =
                applyKeyframePropertySnapshots(composition, afterSnapshots);
            if (!self) {
              return applied;
            }
            ArtifactLayerSelectionManager *selectionManager = nullptr;
            if (auto *app = ArtifactApplicationManager::instance()) {
              selectionManager = app->layerSelectionManager();
            }
            self->syncSelectionState(composition, selectionManager,
                                     self->impl_->trackRows_, true);
            self->setSelectedKeyframeKeys(beforeSelectionKeys);
            return applied;
          }},
          TimelineKeyframeSnapshotCommand::Operation{
          [self, composition, beforeSnapshots, beforeSelectionKeys]() {
            const bool applied =
                applyKeyframePropertySnapshots(composition, beforeSnapshots);
            if (!self) {
              return applied;
            }
            ArtifactLayerSelectionManager *selectionManager = nullptr;
            if (auto *app = ArtifactApplicationManager::instance()) {
              selectionManager = app->layerSelectionManager();
            }
            self->syncSelectionState(composition, selectionManager,
                                     self->impl_->trackRows_, true);
            self->setSelectedKeyframeKeys(beforeSelectionKeys);
            return applied;
          }}), composition, beforeSnapshots)) {
        setSelectedKeyframeKeys(beforeSelectionKeys);
        return false;
      }
    }
    timelineDebugMessage(
        QStringLiteral("Applied keyframe anchor to %1 %2")
            .arg(applied)
            .arg(formatKeyframeNoun(applied)));
    update();
    return true;
  }
  return false;
}

bool ArtifactTimelineTrackPainterView::setSelectedKeyframeColorLabel(
    ArtifactCore::KeyFrame::ColorLabel label) {
  if (!impl_) {
    return false;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return false;
  }

  QVector<KeyframeMarkerVisual> targets = selectedKeyframeMarkers();
  if (targets.isEmpty() && impl_->hoverMarkerIndex_ >= 0 &&
      impl_->hoverMarkerIndex_ < impl_->keyframeMarkers_.size()) {
    targets.push_back(impl_->keyframeMarkers_[impl_->hoverMarkerIndex_]);
  }
  if (targets.isEmpty()) {
    return false;
  }

  const auto refs = collectPropertyRefsFromMarkers(targets);
  const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
  const QSet<QString> beforeSelectionKeys = impl_->selectedMarkerKeys_;
  int applied = 0;
  for (const auto &marker : targets) {
    const auto layer = composition->layerById(marker.layerId);
    if (!layer) {
      continue;
    }
    const auto property = findLayerPropertyByPath(layer, marker.propertyPath);
    if (!property || !property->isAnimatable()) {
      continue;
    }
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    const RationalTime time(frame, std::max<qint64>(1, static_cast<qint64>(timelineFrameRateScale(composition))));
    if (!property->hasKeyFrameAt(time)) {
      continue;
    }
    property->setKeyFrameColorLabelAt(time, label);
    ++applied;
  }

  if (applied > 0) {
    const auto afterSnapshots = captureKeyframePropertySnapshots(composition, refs);
    if (auto *mgr = UndoManager::instance()) {
      QPointer<ArtifactTimelineTrackPainterView> self(this);
      if (!pushTimelineKeyframeSnapshotWithRollback(
              mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
          QStringLiteral("Set Keyframe Color Label"),
          TimelineKeyframeSnapshotCommand::Operation{
          [self, composition, afterSnapshots, beforeSelectionKeys]() {
            const bool applied =
                applyKeyframePropertySnapshots(composition, afterSnapshots);
            if (!self) {
              return applied;
            }
            ArtifactLayerSelectionManager *selectionManager = nullptr;
            if (auto *app = ArtifactApplicationManager::instance()) {
              selectionManager = app->layerSelectionManager();
            }
            self->syncSelectionState(composition, selectionManager,
                                     self->impl_->trackRows_, true);
            self->setSelectedKeyframeKeys(beforeSelectionKeys);
            return applied;
          }},
          TimelineKeyframeSnapshotCommand::Operation{
          [self, composition, beforeSnapshots, beforeSelectionKeys]() {
            const bool applied =
                applyKeyframePropertySnapshots(composition, beforeSnapshots);
            if (!self) {
              return applied;
            }
            ArtifactLayerSelectionManager *selectionManager = nullptr;
            if (auto *app = ArtifactApplicationManager::instance()) {
              selectionManager = app->layerSelectionManager();
            }
            self->syncSelectionState(composition, selectionManager,
                                     self->impl_->trackRows_, true);
            self->setSelectedKeyframeKeys(beforeSelectionKeys);
            return applied;
          }}), composition, beforeSnapshots)) {
        setSelectedKeyframeKeys(beforeSelectionKeys);
        return false;
      }
    }
    timelineDebugMessage(
        QStringLiteral("Applied keyframe color label to %1 %2")
            .arg(applied)
            .arg(formatKeyframeNoun(applied)));
    update();
    return true;
  }
  return false;
}

bool ArtifactTimelineTrackPainterView::hasNumericSelectedKeyframes() const {
  if (!impl_) {
    return false;
  }

  ArtifactCompositionPtr currentComposition;
  if (auto *svc = ArtifactProjectService::instance()) {
    currentComposition = svc->currentComposition().lock();
  }
  if (!currentComposition) {
    return false;
  }

  const auto selectedMarkers = selectedKeyframeMarkers();
  if (selectedMarkers.isEmpty()) {
    return false;
  }

  for (const auto &marker : selectedMarkers) {
    const auto layer = currentComposition->layerById(marker.layerId);
    if (!layer) {
      return false;
    }
    const auto property = findLayerPropertyByPath(layer, marker.propertyPath);
    if (!property) {
      return false;
    }
    const auto type = property->getType();
    if (type != ArtifactCore::PropertyType::Float &&
        type != ArtifactCore::PropertyType::Integer) {
      return false;
    }
  }

  return true;
}

bool ArtifactTimelineTrackPainterView::promptSetSelectedKeyframeValue() {
  if (!impl_) {
    return false;
  }

  ArtifactCompositionPtr currentComposition;
  if (auto *svc = ArtifactProjectService::instance()) {
    currentComposition = svc->currentComposition().lock();
  }
  if (!currentComposition) {
    return false;
  }

  const QVector<KeyframeMarkerVisual> selectedMarkers = selectedKeyframeMarkers();
  if (selectedMarkers.isEmpty()) {
    return false;
  }
  if (!hasNumericSelectedKeyframes()) {
    return false;
  }

  bool accepted = false;
  const double nextValue = QInputDialog::getDouble(
      this, tt("timeline.set_keyframe_value_title", "Set Keyframe Value"),
      tt("timeline.keyframe_value_prompt", "Value"), 0.0, -1000000.0,
      1000000.0, 3, &accepted);
  if (!accepted) {
    return false;
  }

  QVector<KeyframePropertySnapshot> beforeSnapshots;
  QVector<KeyframePropertySnapshot> afterSnapshots;
  if (!applyNumericValueToSelectedKeyframeMarkers(
          currentComposition, selectedMarkers, nextValue, &beforeSnapshots,
          &afterSnapshots)) {
    return false;
  }

  if (auto *mgr = UndoManager::instance()) {
    QPointer<ArtifactTimelineTrackPainterView> self(this);
    const auto trackRows = impl_->trackRows_;
    const QSet<QString> selectionKeys = impl_->selectedMarkerKeys_;
    if (!pushTimelineKeyframeSnapshotWithRollback(
            mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
        QStringLiteral("Set Keyframe Value"),
        TimelineKeyframeSnapshotCommand::Operation{
        [self, currentComposition, afterSnapshots, selectionKeys, trackRows]() {
          const bool applied =
              applyKeyframePropertySnapshots(currentComposition, afterSnapshots);
          if (!self) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          self->syncSelectionState(currentComposition, selectionManager,
                                   trackRows, true);
          self->setSelectedKeyframeKeys(selectionKeys);
          return applied;
        }},
        TimelineKeyframeSnapshotCommand::Operation{
        [self, currentComposition, beforeSnapshots, selectionKeys, trackRows]() {
          const bool applied =
              applyKeyframePropertySnapshots(currentComposition, beforeSnapshots);
          if (!self) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          self->syncSelectionState(currentComposition, selectionManager,
                                   trackRows, true);
          self->setSelectedKeyframeKeys(selectionKeys);
          return applied;
        }}), currentComposition, beforeSnapshots)) {
      setSelectedKeyframeKeys(selectionKeys);
      return false;
    }
  }

  ArtifactLayerSelectionManager *selectionManager = nullptr;
  if (auto *app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }
  syncSelectionState(currentComposition, selectionManager, impl_->trackRows_, true);
  setSelectedKeyframeKeys(impl_->selectedMarkerKeys_);
  timelineDebugMessage(
      QStringLiteral("Set value on %1 %2")
          .arg(selectedMarkers.size())
          .arg(formatKeyframeNoun(selectedMarkers.size())));
  update();
  return true;
}

bool ArtifactTimelineTrackPainterView::duplicateSelectedKeyframeMarkersAtCurrentFrame() {
  if (!impl_) {
    return false;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return false;
  }

  QVector<KeyframeMarkerVisual> targets = selectedKeyframeMarkers();
  if (targets.isEmpty() && impl_->hoverMarkerIndex_ >= 0 &&
      impl_->hoverMarkerIndex_ < impl_->keyframeMarkers_.size()) {
    targets.push_back(impl_->keyframeMarkers_[impl_->hoverMarkerIndex_]);
  }
  if (targets.isEmpty()) {
    return false;
  }

  const qint64 frame = static_cast<qint64>(std::llround(
      std::max<double>(0.0, std::min<double>(impl_->currentFrame_, impl_->durationFrames_ - 1.0))));
  const auto refs = collectPropertyRefsFromMarkers(targets);
  const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
  const QSet<QString> beforeSelectionKeys = impl_->selectedMarkerKeys_;
  QSet<QString> nextSelectionKeys;
  int mergedExistingKeyframeCount = 0;
  const bool changed =
      duplicateSelectedKeyframeMarkersAtFrame(
          composition, targets, frame, &nextSelectionKeys, &mergedExistingKeyframeCount);
  if (!changed) {
    return false;
  }

  const auto afterSnapshots = captureKeyframePropertySnapshots(composition, refs);
  if (auto *mgr = UndoManager::instance()) {
    QPointer<ArtifactTimelineTrackPainterView> self(this);
    const QSet<QString> afterSelectionKeys = nextSelectionKeys;
    if (!pushTimelineKeyframeSnapshotWithRollback(
            mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
        QStringLiteral("Duplicate Selected Keyframes Here"),
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, afterSnapshots, afterSelectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, afterSnapshots);
          if (!self) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          self->syncSelectionState(composition, selectionManager,
                                   self->impl_->trackRows_, true);
          self->setSelectedKeyframeKeys(afterSelectionKeys);
          return applied;
        }},
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, beforeSnapshots, beforeSelectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, beforeSnapshots);
          if (!self) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          self->syncSelectionState(composition, selectionManager,
                                   self->impl_->trackRows_, true);
          self->setSelectedKeyframeKeys(beforeSelectionKeys);
          return applied;
        }}), composition, beforeSnapshots)) {
      setSelectedKeyframeKeys(beforeSelectionKeys);
      return false;
    }
  }

  if (!nextSelectionKeys.isEmpty()) {
    impl_->selectedMarkerKeys_ = std::move(nextSelectionKeys);
  }
  ArtifactLayerSelectionManager *selectionManager = nullptr;
  if (auto *app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }
  syncSelectionState(composition, selectionManager, impl_->trackRows_, true);
  const QString mergeNote = mergedExistingKeyframeCount > 0
                                ? (mergedExistingKeyframeCount == 1
                                       ? QStringLiteral(" (merged 1 existing keyframe at destination)")
                                       : QStringLiteral(" (merged %1 existing keyframes at destination)")
                                             .arg(mergedExistingKeyframeCount))
                                : QString();
  timelineDebugMessage(
      QStringLiteral("Duplicated %1 %3 at F%2%4")
          .arg(static_cast<int>(targets.size()))
          .arg(frame)
          .arg(formatKeyframeNoun(static_cast<int>(targets.size())))
          .arg(mergeNote));
  update();
  return true;
}

bool ArtifactTimelineTrackPainterView::distributeSelectedKeyframeMarkersEvenly() {
  if (!impl_) {
    return false;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return false;
  }

  const QVector<KeyframeMarkerVisual> targets = selectedKeyframeMarkers();
  if (targets.size() < 2) {
    return false;
  }

  const auto refs = collectPropertyRefsFromMarkers(targets);
  const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
  const QSet<QString> beforeSelectionKeys = impl_->selectedMarkerKeys_;
  auto records = collectSelectedKeyframeRecords(composition, targets);
  if (records.size() < 2) {
    return false;
  }

  QSet<QString> nextSelectionKeys;
  int movedCount = 0;
  const bool changed =
      applyEvenKeyframeDistribution(composition, &records, &nextSelectionKeys,
                                    &movedCount);
  if (!changed) {
    return false;
  }

  const auto afterSnapshots = captureKeyframePropertySnapshots(composition, refs);
  if (auto *mgr = UndoManager::instance()) {
    QPointer<ArtifactTimelineTrackPainterView> self(this);
    const QSet<QString> afterSelectionKeys = nextSelectionKeys;
    if (!pushTimelineKeyframeSnapshotWithRollback(
            mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
        QStringLiteral("Distribute Selected Keyframes Evenly"),
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, afterSnapshots, afterSelectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, afterSnapshots);
          if (!self) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          self->syncSelectionState(composition, selectionManager,
                                   self->impl_->trackRows_, true);
          self->setSelectedKeyframeKeys(afterSelectionKeys);
          return applied;
        }},
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, beforeSnapshots, beforeSelectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, beforeSnapshots);
          if (!self) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          self->syncSelectionState(composition, selectionManager,
                                   self->impl_->trackRows_, true);
          self->setSelectedKeyframeKeys(beforeSelectionKeys);
          return applied;
        }}), composition, beforeSnapshots)) {
      setSelectedKeyframeKeys(beforeSelectionKeys);
      return false;
    }
  }

  if (!nextSelectionKeys.isEmpty()) {
    impl_->selectedMarkerKeys_ = std::move(nextSelectionKeys);
  }
  ArtifactLayerSelectionManager *selectionManager = nullptr;
  if (auto *app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }
  syncSelectionState(composition, selectionManager, impl_->trackRows_, true);
  timelineDebugMessage(
      QStringLiteral("Distributed %1 %2 evenly")
          .arg(movedCount)
          .arg(formatKeyframeNoun(movedCount)));
  update();
  return true;
}

bool ArtifactTimelineTrackPainterView::repeatSelectedKeyframeMarkersAtCurrentFrame() {
  if (!impl_) {
    return false;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return false;
  }

  QVector<KeyframeMarkerVisual> targets = selectedKeyframeMarkers();
  if (targets.isEmpty() && impl_->hoverMarkerIndex_ >= 0 &&
      impl_->hoverMarkerIndex_ < impl_->keyframeMarkers_.size()) {
    targets.push_back(impl_->keyframeMarkers_[impl_->hoverMarkerIndex_]);
  }
  if (targets.isEmpty()) {
    return false;
  }

  bool ok = false;
  const int repeatCount = QInputDialog::getInt(
      this, QStringLiteral("Repeat Selected Keyframes"),
      QStringLiteral("Copies to create:"), 2, 1, 24, 1, &ok);
  if (!ok) {
    return false;
  }

  const auto refs = collectPropertyRefsFromMarkers(targets);
  const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
  const QSet<QString> beforeSelectionKeys = impl_->selectedMarkerKeys_;
  const auto records = collectSelectedKeyframeRecords(composition, targets);
  if (records.isEmpty()) {
    return false;
  }

  const qint64 baseFrame = static_cast<qint64>(
      std::llround(std::max(0.0, impl_->currentFrame_)));
  QSet<QString> nextSelectionKeys;
  int mergedExistingKeyframeCount = 0;
  const bool changed = repeatSelectedKeyframeRecords(
      composition, records, baseFrame, repeatCount, &nextSelectionKeys,
      &mergedExistingKeyframeCount);
  if (!changed) {
    return false;
  }

  const auto afterSnapshots = captureKeyframePropertySnapshots(composition, refs);
  if (auto *mgr = UndoManager::instance()) {
    QPointer<ArtifactTimelineTrackPainterView> self(this);
    const QSet<QString> afterSelectionKeys = nextSelectionKeys;
    if (!pushTimelineKeyframeSnapshotWithRollback(
            mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
        QStringLiteral("Repeat Selected Keyframes"),
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, afterSnapshots, afterSelectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, afterSnapshots);
          if (!self) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          self->syncSelectionState(composition, selectionManager,
                                   self->impl_->trackRows_, true);
          self->setSelectedKeyframeKeys(afterSelectionKeys);
          return applied;
        }},
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, beforeSnapshots, beforeSelectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, beforeSnapshots);
          if (!self) {
            return applied;
          }
          ArtifactLayerSelectionManager *selectionManager = nullptr;
          if (auto *app = ArtifactApplicationManager::instance()) {
            selectionManager = app->layerSelectionManager();
          }
          self->syncSelectionState(composition, selectionManager,
                                   self->impl_->trackRows_, true);
          self->setSelectedKeyframeKeys(beforeSelectionKeys);
          return applied;
        }}), composition, beforeSnapshots)) {
      setSelectedKeyframeKeys(beforeSelectionKeys);
      return false;
    }
  }

  if (!nextSelectionKeys.isEmpty()) {
    impl_->selectedMarkerKeys_ = std::move(nextSelectionKeys);
  }
  ArtifactLayerSelectionManager *selectionManager = nullptr;
  if (auto *app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }
  syncSelectionState(composition, selectionManager, impl_->trackRows_, true);
  const QString mergeNote =
      mergedExistingKeyframeCount > 0
          ? QStringLiteral(" (merged %1 existing keyframe%2)")
                .arg(mergedExistingKeyframeCount)
                .arg(mergedExistingKeyframeCount == 1 ? QString() : QStringLiteral("s"))
          : QString();
  timelineDebugMessage(
      QStringLiteral("Repeated %1 %2 at F%3%4")
          .arg(static_cast<int>(targets.size()))
          .arg(formatKeyframeNoun(static_cast<int>(targets.size())))
          .arg(baseFrame)
          .arg(mergeNote));
  update();
  return true;
}

bool ArtifactTimelineTrackPainterView::hasSelectedKeyframes() const {
  return !selectedMarkerIndices(impl_->keyframeMarkers_).isEmpty();
}

void ArtifactTimelineTrackPainterView::syncSelectionState(
    const ArtifactCompositionPtr &composition,
    ArtifactLayerSelectionManager *selectionManager,
    const QVector<TimelineRowDescriptor> &trackRows,
    const bool forceRefresh) {
  impl_->trackRows_ = trackRows;
  QSet<LayerID> selectedLayerIds;
  if (selectionManager) {
    const auto selectedLayers = selectionManager->selectedLayers();
    selectedLayerIds.reserve(selectedLayers.size());
    for (const auto &layer : selectedLayers) {
      if (layer) {
        selectedLayerIds.insert(layer->id());
      }
    }
    if (selectedLayerIds.isEmpty()) {
      if (auto currentLayer = selectionManager->currentLayer()) {
        selectedLayerIds.insert(currentLayer->id());
      }
    }
  }

  const ArtifactAbstractComposition *compositionPtr = composition.get();
  if (!forceRefresh && !impl_->selectionSyncDirty_ &&
      impl_->lastSyncedComposition_ == compositionPtr &&
      impl_->lastSyncedSelectedLayerIds_ == selectedLayerIds &&
      sameVisualList(impl_->lastSyncedTrackRows_, trackRows,
                     sameTimelineRowDescriptor)) {
    return;
  }

  QRectF dirtyRect;
  bool hasDirty = false;
  bool changed = false;
  for (auto &clip : impl_->clips_) {
    if (clip.kind == TrackClipVisual::Kind::Transition) {
      continue;
    }
    const bool selected = selectedLayerIds.contains(clip.layerId);
    if (clip.selected != selected) {
      const QRectF rect =
          clipRectFor(clip, impl_->trackHeights_, impl_->trackTops_,
                      impl_->pixelsPerFrame_,
                      impl_->horizontalOffset_, impl_->verticalOffset_);
      clip.selected = selected;
      if (rect.isValid()) {
        dirtyRect = hasDirty ? dirtyRect.united(rect) : rect;
        hasDirty = true;
      }
      changed = true;
    }
  }

  const auto newMarkers =
      collectKeyframeMarkers(composition, selectionManager, trackRows,
                             impl_->propertyChannelFilter_,
                             impl_->selectedPropertyPaths_);
  bool selectionChanged = false;
  if (!sameVisualList(impl_->keyframeMarkers_, newMarkers,
                      sameKeyframeMarkerVisual)) {
    impl_->keyframeMarkers_ = newMarkers;
    selectionChanged = reconcileMarkerSelection(impl_->keyframeMarkers_,
                                                impl_->selectedMarkerKeys_);
    changed = true;
  } else {
    selectionChanged = reconcileMarkerSelection(impl_->keyframeMarkers_,
                                                impl_->selectedMarkerKeys_);
  }
  if (changed || selectionChanged) {
    impl_->rebuildMarkerCaches();
    touchTimelineVisuals();
  }

  if (changed) {
    update((hasDirty ? dirtyRect : QRectF(rect()))
               .adjusted(-2.0, -2.0, 2.0, 2.0)
               .toAlignedRect());
  } else if (selectionChanged) {
    update();
  }

  if (selectionChanged) {
    keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
  }

  impl_->lastSyncedComposition_ = compositionPtr;
  impl_->lastSyncedSelectedLayerIds_ = selectedLayerIds;
  impl_->lastSyncedTrackRows_ = trackRows;
  impl_->selectionSyncDirty_ = false;
}

QVector<ArtifactTimelineTrackPainterView::TrackClipVisual>
ArtifactTimelineTrackPainterView::clips() const {
  return impl_->clips_;
}

const QVector<ArtifactTimelineTrackPainterView::TrackClipVisual>&
ArtifactTimelineTrackPainterView::clipsView() const {
  return impl_->clips_;
}

ArtifactTimelineTrackPainterView::TrackClipVisual
ArtifactTimelineTrackPainterView::hoveredClip() const {
  if (impl_->hoverClipIndex_ < 0 ||
      impl_->hoverClipIndex_ >= impl_->clips_.size()) {
    return {};
  }
  return impl_->clips_[impl_->hoverClipIndex_];
}

const QVector<int>& ArtifactTimelineTrackPainterView::trackTopsView() const {
  return impl_->trackTops_;
}

QSize ArtifactTimelineTrackPainterView::minimumSizeHint() const {
  int h = 0;
  for (int i = 0; i < impl_->trackHeights_.size(); ++i) {
    h += impl_->trackHeights_[i];
    if (i + 1 < impl_->trackHeights_.size()) {
      h += kTrackSpacing;
    }
  }
  return QSize(320, std::max(120, h));
}

void ArtifactTimelineTrackPainterView::paintEvent(QPaintEvent *event) {
  ArtifactCore::ProfileTimer _profTimer("TimelineTrackPaint",
                                        ArtifactCore::ProfileCategory::UI);
  QPainter p(this);
  TimelinePlayheadDraw::enableTimelinePainterHints(p);
  const TimelineThemeColors theme = timelineThemeColors();

  const QRect dirtyRect = event->rect();
  const QColor canvasColor = theme.background;
  p.fillRect(dirtyRect, canvasColor);

  const QRect fullRect = rect();
  const double ppf = impl_->pixelsPerFrame_;
  const double xOffset = impl_->horizontalOffset_;
  const double yOffset = impl_->verticalOffset_;
  int firstVisibleTrack = 0;
  while (firstVisibleTrack < impl_->trackHeights_.size()) {
    const int rowTop =
        impl_->trackTops_.value(firstVisibleTrack) - static_cast<int>(std::round(yOffset));
    const int rowBottom = rowTop + impl_->trackHeights_[firstVisibleTrack];
    if (rowBottom >= dirtyRect.top()) {
      break;
    }
    ++firstVisibleTrack;
  }
  int lastVisibleTrack = impl_->trackHeights_.size() - 1;
  while (lastVisibleTrack >= firstVisibleTrack) {
    const int rowTop =
        impl_->trackTops_.value(lastVisibleTrack) - static_cast<int>(std::round(yOffset));
    if (rowTop <= dirtyRect.bottom()) {
      break;
    }
    --lastVisibleTrack;
  }

  QVector<int> visibleClipIndices;
  QVector<int> visibleMarkerIndices;
  for (int trackIndex = firstVisibleTrack; trackIndex <= lastVisibleTrack;
       ++trackIndex) {
    if (trackIndex >= 0 && trackIndex < impl_->clipIndicesByTrack_.size()) {
      visibleClipIndices += impl_->clipIndicesByTrack_[trackIndex];
    }
    if (trackIndex >= 0 && trackIndex < impl_->markerIndicesByTrack_.size()) {
      visibleMarkerIndices += impl_->markerIndicesByTrack_[trackIndex];
    }
  }

  for (int i = firstVisibleTrack; i <= lastVisibleTrack; ++i) {
    const int rowH = impl_->trackHeights_[i];
    const double rowTop = impl_->trackTops_.value(i) - yOffset;
    const auto &row =
        (i >= 0 && i < impl_->trackRows_.size()) ? impl_->trackRows_.at(i)
                                                 : TimelineRowDescriptor{};
    const bool isSelectedPropertyLane =
        row.kind == TimelineRowKind::Property && !row.layerId.isNil() &&
        impl_->lastSyncedSelectedLayerIds_.contains(row.layerId);

    if (isSelectedPropertyLane) {
      QColor laneTint = theme.accent;
      laneTint.setAlpha(10);
      p.fillRect(QRectF(0.0, rowTop, fullRect.width(), rowH), laneTint);
      QColor laneStrip = theme.accent;
      laneStrip.setAlpha(104);
      p.fillRect(QRectF(0.0, rowTop, 2.0, rowH), laneStrip);
    }
    QColor rowDivider = theme.border;
    rowDivider.setAlpha(62);
    p.setPen(QPen(rowDivider, 1));
    p.drawLine(0, rowTop + rowH, fullRect.width(), rowTop + rowH);
  }

  // Vertical frame grid (tick lines only, no labels). Keep major marks far
  // enough apart to remain useful while reducing visual noise when zoomed
  // out. The 1/2/5 progression avoids the uneven density of repeated x2
  // steps and mirrors the spacing convention used by DCC rulers.
  const double minMajorLabelPx = 120.0;
  int majorStep = 1;
  while (static_cast<double>(majorStep) * ppf < minMajorLabelPx) {
    if (majorStep == 1) {
      majorStep = 2;
    } else if (majorStep == 2) {
      majorStep = 5;
    } else {
      majorStep *= 2;
    }
  }
  const int mediumStep = std::max(1, majorStep / 2);
  const int startFrame = std::max(
      0, static_cast<int>(std::floor((xOffset + dirtyRect.left()) / ppf)));
  const int endFrame =
      static_cast<int>(std::ceil((xOffset + dirtyRect.right()) / ppf));
  for (int f = startFrame; f <= endFrame; ++f) {
    const double x = f * ppf - xOffset;
    const bool major = (f % majorStep) == 0;
    const bool medium = !major && (f % mediumStep) == 0 &&
                        mediumStep * ppf >= 32.0;
    if (!major && !medium) {
      continue;
    }
    QColor gridColor = theme.border;
    const float contrastScale = Accessibility::contrastScale();
    const int baseAlpha = major ? 44 : 18;
    gridColor.setAlpha(std::clamp(
        static_cast<int>(baseAlpha * contrastScale), 12, 120));
    const qreal lineWidth = std::max(1.0f, contrastScale);
    p.setPen(QPen(gridColor, lineWidth));
    p.drawLine(QPointF(x, dirtyRect.top()), QPointF(x, dirtyRect.bottom()));
  }

  // Composition markers are read-only guides, separate from keyframe markers.
  for (const auto& marker : impl_->compositionMarkers_) {
    const double x = marker.frame * ppf - xOffset;
    if (x < dirtyRect.left() - 8.0 || x > dirtyRect.right() + 8.0) {
      continue;
    }
    QColor color = marker.color.isValid() ? marker.color : theme.accent;
    color.setAlpha(210);
    p.setPen(QPen(color, 1.0));
    p.drawLine(QPointF(x, dirtyRect.top()), QPointF(x, dirtyRect.bottom()));
    const double markerTop = dirtyRect.top();
    const QPolygonF triangle = marker.chapter
        ? QPolygonF{QPointF(x, markerTop), QPointF(x - 4.0, markerTop + 4.0),
                    QPointF(x, markerTop + 8.0), QPointF(x + 4.0, markerTop + 4.0)}
        : QPolygonF{QPointF(x, markerTop), QPointF(x - 4.0, markerTop + 7.0),
                    QPointF(x + 4.0, markerTop + 7.0)};
    p.setBrush(color);
    p.setPen(Qt::NoPen);
    p.drawPolygon(triangle);

    // Keep the overview uncluttered; reveal marker comments only when the
    // timeline is zoomed enough for a label to remain readable.
    if (ppf >= 4.0 && !marker.comment.trimmed().isEmpty()) {
      const QString label = marker.comment.trimmed().left(48);
      const QFont baseFont = p.font();
      QFont labelFont = p.font();
      labelFont.setPointSizeF(std::max(7.0, labelFont.pointSizeF() - 1.0));
      p.setFont(labelFont);
      QColor labelColor = color;
      labelColor.setAlpha(235);
      p.setPen(labelColor);
      const QRectF labelRect(x + 5.0, dirtyRect.top() + 8.0,
                             std::max(0.0, dirtyRect.right() - x - 5.0),
                             QFontMetrics(labelFont).height());
      p.drawText(labelRect, Qt::AlignLeft | Qt::AlignVCenter, label);
      p.setFont(baseFont);
    }
  }

  // Layer markers: small diamonds on their layer rows.
  for (const auto& marker : impl_->layerMarkers_) {
    if (marker.trackIndex < 0 ||
        marker.trackIndex >= impl_->trackTops_.size()) {
      continue;
    }
    const double x = marker.frame * ppf - xOffset;
    if (x < dirtyRect.left() - 8.0 || x > dirtyRect.right() + 8.0) {
      continue;
    }
    const int rowTop = impl_->trackTops_[marker.trackIndex] -
                       static_cast<int>(std::round(yOffset));
    const int rowH =
        (marker.trackIndex >= 0 &&
         marker.trackIndex < impl_->trackHeights_.size())
            ? impl_->trackHeights_[marker.trackIndex]
            : kDefaultTrackHeight;
    if (rowTop + rowH < dirtyRect.top() || rowTop > dirtyRect.bottom()) {
      continue;
    }
    QColor color = marker.color.isValid() ? marker.color : theme.accent;
    color.setAlpha(230);
    const double cy = rowTop + 6.0;
    const QPolygonF diamond = marker.chapter
        ? QPolygonF{QPointF(x, cy - 5.0), QPointF(x - 4.0, cy),
                    QPointF(x, cy + 5.0), QPointF(x + 4.0, cy)}
        : QPolygonF{QPointF(x, cy - 4.0), QPointF(x - 4.0, cy),
                    QPointF(x, cy + 4.0), QPointF(x + 4.0, cy)};
    p.setBrush(color);
    p.setPen(Qt::NoPen);
    p.drawPolygon(diamond);
    p.setPen(QPen(color, 1.0));
    p.drawLine(QPointF(x, cy + 5.0),
               QPointF(x, std::min(static_cast<double>(rowTop + rowH), cy + 12.0)));
  }

  // Clips.
  p.setRenderHint(QPainter::Antialiasing, true);
  const QFontMetrics metrics = p.fontMetrics();
  for (const int i : visibleClipIndices) {
    if (i < 0 || i >= impl_->clips_.size()) {
      continue;
    }
    const auto &clip = impl_->clips_[i];

    // クリップの描画範囲を計算
    const double clipX = clip.startFrame * ppf - xOffset;
    const double clipW = clip.durationFrame * ppf;

    // Y座標を特定するために再度ループ（キャッシュしておくと高速だが、まずは単純に）
    const int clipY = impl_->trackTops_.value(clip.trackIndex) -
                      static_cast<int>(std::round(yOffset));
    const int clipH =
        (clip.trackIndex >= 0 && clip.trackIndex < impl_->trackHeights_.size())
            ? impl_->trackHeights_[clip.trackIndex]
            : kDefaultTrackHeight;

    // 可視性チェック
    if (clipX + clipW < dirtyRect.left() || clipX > dirtyRect.right() ||
        clipY + clipH < dirtyRect.top() || clipY > dirtyRect.bottom()) {
      continue;
    }

    if (clip.trackIndex < 0 || clip.trackIndex >= impl_->trackHeights_.size()) {
      continue;
    }
    const int trackTop = impl_->trackTops_.value(clip.trackIndex);
    const int trackH = impl_->trackHeights_[clip.trackIndex];
    const double x = clip.startFrame * ppf - xOffset;
    const double w = std::max(2.0, clip.durationFrame * ppf);
    const bool isHovered = (i == impl_->hoverClipIndex_);
    const bool isSelected = clip.selected;
    const bool isTransition =
        clip.kind == TrackClipVisual::Kind::Transition;
    const bool isRelationship =
        clip.kind == TrackClipVisual::Kind::GroupContainer || isTransition;
    const double barHeight = isRelationship
        ? std::min(16.0, std::max(10.0, trackH - 8.0))
        : std::max(8, trackH - 4);
    const double transitionMarkerWidth = 18.0;
    const double visualX = isTransition && !isSelected
        ? x + w * 0.5 - transitionMarkerWidth * 0.5
        : x;
    const double visualWidth = isTransition && !isSelected
        ? transitionMarkerWidth
        : w;
    QRectF clipRect(visualX, trackTop + (trackH - barHeight) * 0.5 - yOffset,
                    visualWidth, barHeight);
    if (!clipRect.intersects(QRectF(fullRect))) {
      continue;
    }

    if (clip.hasTrimSourceRange) {
      const QRectF sourceRect =
          sourceClipRectFor(clip, impl_->trackHeights_, impl_->trackTops_, ppf,
                            xOffset, yOffset);
      if (sourceRect.isValid()) {
        QColor sourceFill = clip.fillColor;
        sourceFill.setAlpha(54);
        QColor sourceBorder = clip.fillColor.lighter(118);
        sourceBorder.setAlpha(92);
        drawClipBar(p, sourceRect, impl_->clipBarStyle_, sourceFill,
                    QPen(sourceBorder, 1.0));
      }
    }

    QColor fill = clip.fillColor;
    fill.setAlpha(255);
    if (isHovered && !isSelected) {
      fill = fill.lighter(108);
    }
    const QColor selectedFill(39, 104, 169);
    const QColor border = isSelected ? theme.accent.lighter(130)
                                     : fill.lighter(132);
    drawClipBar(p, clipRect, impl_->clipBarStyle_,
                isSelected && !isTransition ? selectedFill : fill,
                QPen(border, isSelected ? 2 : 1));

    if (isTransition) {
      if (!isSelected) {
        p.save();
        QFont markerFont = p.font();
        markerFont.setBold(true);
        p.setFont(markerFont);
        p.setPen(QColor(28, 31, 36));
        p.drawText(clipRect, Qt::AlignCenter, QStringLiteral("T"));
        p.restore();
      } else if (clipRect.width() >= 34.0) {
        p.setPen(theme.text);
        p.drawText(clipRect.adjusted(7.0, 0.0, -7.0, 0.0),
                   Qt::AlignVCenter | Qt::AlignLeft,
                   metrics.elidedText(clip.title, Qt::ElideRight,
                                      std::max(0, qRound(clipRect.width() - 14.0))));
      }
      if (isSelected) {
        p.setPen(QPen(theme.accent.lighter(145), 1.5));
        p.drawLine(QPointF(clipRect.left() + 1.0, clipRect.top() + 2.0),
                   QPointF(clipRect.left() + 1.0, clipRect.bottom() - 2.0));
        p.drawLine(QPointF(clipRect.right() - 1.0, clipRect.top() + 2.0),
                   QPointF(clipRect.right() - 1.0, clipRect.bottom() - 2.0));
      }
      if (isSelected || isHovered) {
        const QColor rim = isSelected ? theme.accent.lighter(135)
                                      : QColor(255, 255, 255, 110);
        drawClipBar(p, clipRect.adjusted(1.0, 1.0, -1.0, -1.0),
                    impl_->clipBarStyle_, QColor(),
                    QPen(rim, isSelected ? 2.0 : 1.2), false);
      }
      continue;
    }

    if (clip.kind == TrackClipVisual::Kind::Video &&
        !clip.videoThumbnails.isEmpty() && clipRect.width() > 36.0 &&
        clipRect.height() > 18.0) {
      const double tileWidth = clipRect.width() /
          static_cast<double>(clip.videoThumbnails.size());
      for (int thumbnailIndex = 0;
           thumbnailIndex < clip.videoThumbnails.size(); ++thumbnailIndex) {
        const QImage& thumbnail = clip.videoThumbnails[thumbnailIndex];
        if (thumbnail.isNull()) {
          continue;
        }
        const QRectF tileRect(
            clipRect.left() + tileWidth * thumbnailIndex, clipRect.top(),
            tileWidth + 0.5, clipRect.height());
        const QSizeF fittedSize = QSizeF(thumbnail.size()).scaled(
            tileRect.size(), Qt::KeepAspectRatio);
        const QRectF imageRect(tileRect.center().x() - fittedSize.width() * 0.5,
                               tileRect.center().y() - fittedSize.height() * 0.5,
                               fittedSize.width(), fittedSize.height());
        p.drawImage(imageRect, thumbnail);
        p.fillRect(tileRect, QColor(0, 0, 0, 42));
      }
    }
    if (clip.kind == TrackClipVisual::Kind::Generic &&
        !clip.imageThumbnail.isNull() && clipRect.width() > 36.0 &&
        clipRect.height() > 18.0) {
      const QSizeF fittedSize = QSizeF(clip.imageThumbnail.size()).scaled(
          clipRect.size(), Qt::KeepAspectRatio);
      const QRectF imageRect(
          clipRect.center().x() - fittedSize.width() * 0.5,
          clipRect.center().y() - fittedSize.height() * 0.5,
          fittedSize.width(), fittedSize.height());
      p.drawImage(imageRect, clip.imageThumbnail);
      p.fillRect(clipRect, QColor(0, 0, 0, 42));
    }

    if (clip.sourceState != TrackClipVisual::SourceState::Ready && clipRect.width() > 18.0) {
      const bool warning = clip.sourceState == TrackClipVisual::SourceState::Proxy;
      const QColor stateColor = warning ? QColor(240, 181, 63) : QColor(222, 86, 76);
      p.setBrush(stateColor);
      p.setPen(Qt::NoPen);
      const QRectF badge(clipRect.right() - 14.0, clipRect.top() + 3.0, 11.0, 11.0);
      p.drawRoundedRect(badge, 2.0, 2.0);
      p.setPen(theme.background);
      p.drawText(badge, Qt::AlignCenter, clip.sourceState == TrackClipVisual::SourceState::Proxy ? QStringLiteral("P") : QStringLiteral("!"));
    }
    if ((clip.kind == TrackClipVisual::Kind::Audio ||
         clip.kind == TrackClipVisual::Kind::Video) && clip.audioMuted &&
        clipRect.width() > 30.0) {
      const qreal rightInset =
          clip.sourceState == TrackClipVisual::SourceState::Ready ? 14.0 : 28.0;
      const QRectF badge(clipRect.right() - rightInset, clipRect.top() + 3.0,
                        11.0, 11.0);
      p.setBrush(theme.background.lighter(125));
      p.setPen(Qt::NoPen);
      p.drawRoundedRect(badge, 2.0, 2.0);
      p.setPen(theme.text);
      p.drawText(badge, Qt::AlignCenter, QStringLiteral("M"));
    }
    if (clip.kind == TrackClipVisual::Kind::Video && clip.videoHasAudio &&
        clipRect.width() > 44.0) {
      const qreal rightInset = (clip.audioMuted ? 28.0 : 14.0) +
          (clip.sourceState == TrackClipVisual::SourceState::Ready ? 0.0
                                                                   : 14.0);
      const QRectF badge(clipRect.right() - rightInset, clipRect.top() + 3.0,
                        11.0, 11.0);
      p.setBrush(theme.background.lighter(125));
      p.setPen(Qt::NoPen);
      p.drawRoundedRect(badge, 2.0, 2.0);
      p.setPen(theme.text);
      p.drawText(badge, Qt::AlignCenter, QStringLiteral("A"));
    }
    if (clip.kind == TrackClipVisual::Kind::Video &&
        clip.videoSourceIdentity != TrackClipVisual::VideoSourceIdentity::Unlinked &&
        clipRect.width() > 62.0) {
      const qreal rightInset = 14.0 +
          (clip.sourceState == TrackClipVisual::SourceState::Ready ? 0.0 : 14.0) +
          (clip.audioMuted ? 14.0 : 0.0) +
          (clip.videoHasAudio ? 14.0 : 0.0);
      const QRectF badge(clipRect.right() - rightInset, clipRect.top() + 3.0,
                        11.0, 11.0);
      p.setBrush(theme.background.lighter(125));
      p.setPen(Qt::NoPen);
      p.drawRoundedRect(badge, 2.0, 2.0);
      p.setPen(theme.text);
      p.drawText(badge, Qt::AlignCenter,
                 clip.videoSourceIdentity == TrackClipVisual::VideoSourceIdentity::Localized
                     ? QStringLiteral("L") : QStringLiteral("S"));
    }

    if (isSelected || isHovered) {
      const QColor rim = isSelected ? QColor(theme.accent.lighter(135))
                                    : QColor(255, 255, 255, 60);
      drawClipBar(p, clipRect.adjusted(1.0, 1.0, -1.0, -1.0),
                  impl_->clipBarStyle_, QColor(),
                  QPen(rim, isSelected ? 2.0 : 1.0), false);
    }

    if (clip.kind == TrackClipVisual::Kind::Generic && isSelected &&
        !clip.shapePathVertices.isEmpty() && clipRect.width() >= 54.0 &&
        clipRect.height() >= 20.0) {
      const int vertexCount = std::min(
          static_cast<int>(clip.shapePathVertices.size()), 48);
      QPointF anchors[49];
      const auto mapPathPoint = [&clipRect](const QPointF& point) {
        return QPointF(clipRect.left() + point.x() * clipRect.width(),
                      clipRect.top() + point.y() * clipRect.height());
      };
      for (int index = 0; index < vertexCount; ++index) {
        anchors[index] = mapPathPoint(clip.shapePathVertices[index].anchor);
      }
      p.save();
      p.setClipRect(clipRect.adjusted(1.0, 1.0, -1.0, -1.0));
      p.setRenderHint(QPainter::Antialiasing, true);
      p.setPen(QPen(QColor(242, 247, 252, 220), 1.25,
                    Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      p.setBrush(Qt::NoBrush);
      p.drawPolyline(anchors, vertexCount);
      if (clip.shapePathClosed && vertexCount > 2) {
        p.drawLine(anchors[vertexCount - 1], anchors[0]);
      }
      for (int index = 0; index < vertexCount; ++index) {
        const auto& vertex = clip.shapePathVertices[index];
        const QPointF inHandle = mapPathPoint(vertex.inHandle);
        const QPointF outHandle = mapPathPoint(vertex.outHandle);
        if (QLineF(anchors[index], inHandle).length() > 1.0) {
          p.setPen(QPen(QColor(112, 196, 235, 190), 0.8));
          p.drawLine(anchors[index], inHandle);
          p.setBrush(QColor(112, 196, 235, 225));
          p.drawEllipse(inHandle, 1.4, 1.4);
        }
        if (QLineF(anchors[index], outHandle).length() > 1.0) {
          p.setPen(QPen(QColor(242, 190, 102, 190), 0.8));
          p.drawLine(anchors[index], outHandle);
          p.setBrush(QColor(242, 190, 102, 225));
          p.drawEllipse(outHandle, 1.4, 1.4);
        }
        p.setPen(QPen(QColor(28, 34, 40, 220), 0.7));
        p.setBrush(QColor(250, 252, 255, 235));
        p.drawEllipse(anchors[index], 2.0, 2.0);
      }
      p.restore();
    }

    if (!clip.title.isEmpty() && clipRect.width() > 28.0) {
      p.setPen(theme.text);
      p.save();
      if (!clip.textFontFamily.isEmpty()) {
        QFont previewFont = p.font();
        previewFont.setFamily(clip.textFontFamily);
        const int previewPixelSize = std::clamp(
            qRound(clip.textFontSize * 0.22f), 9, 15);
        previewFont.setPixelSize(previewPixelSize);
        p.setFont(previewFont);
      }
      const QFontMetrics clipMetrics(p.font());
      const QString text = clipMetrics.elidedText(
          clip.title, Qt::ElideRight,
          static_cast<int>(clipRect.width()) - (kClipPadding * 2));
      p.drawText(clipRect.adjusted(kClipPadding, 0, -kClipPadding, 0),
                 Qt::AlignVCenter | Qt::AlignLeft, text);
      p.restore();
    }

    // リサイズグリップ (ホバー時 or 選択時にエッジに縦線を描画)
    if ((isHovered || clip.selected) && clipRect.width() > 16.0) {
      const qreal gripY1 = clipRect.center().y() - 5.0;
      const qreal gripY2 = clipRect.center().y() + 5.0;
      const bool slideActive = (impl_->activeTool_ == ToolType::Slide);
      const int gripWidth = slideActive ? 3 : 2;
      const int gripAlpha = slideActive ? 200 : (isHovered ? 130 : 80);
      p.setPen(QPen(QColor(255, 255, 255, gripAlpha), gripWidth,
                    Qt::SolidLine, Qt::RoundCap));
      p.drawLine(QPointF(clipRect.left() + 4.0, gripY1),
                 QPointF(clipRect.left() + 4.0, gripY2));
      p.drawLine(QPointF(clipRect.right() - 4.0, gripY1),
                 QPointF(clipRect.right() - 4.0, gripY2));
      if (slideActive) {
        p.setPen(QPen(theme.accent.lighter(140), 1.0, Qt::SolidLine, Qt::RoundCap));
        const qreal midX = clipRect.center().x();
        p.drawLine(QPointF(midX - 3.0, gripY1), QPointF(midX - 3.0, gripY2));
        p.drawLine(QPointF(midX + 3.0, gripY1), QPointF(midX + 3.0, gripY2));
      }
    }

    if (!clip.waveformPeaks.isEmpty() &&
        clipRect.width() > 20.0 && clipRect.height() > 10.0) {
      const qreal innerTop = clipRect.top() + 5.0;
      const qreal innerBottom = clipRect.bottom() - 5.0;
      const qreal centerY = (innerTop + innerBottom) * 0.5;
      const qreal halfSpan = std::max<qreal>(2.0, (innerBottom - innerTop) * 0.42);
      const QColor waveformColor = isSelected ? theme.background.darker(140)
                                              : theme.text.lighter(110);
      QColor waveformSoft = waveformColor;
      waveformSoft.setAlpha(90);
      if (!clip.waveformPeaks.isEmpty()) {
        const int binCount = clip.waveformPeaks.size();
        const bool hasRms = clip.waveformRms.size() == binCount;
        const qreal innerLeft = clipRect.left() + 4.0;
        const qreal innerRight = clipRect.right() - 4.0;
        const qreal span = std::max<qreal>(1.0, innerRight - innerLeft);

        // Batch-build all bars into a single QPainterPath for faster rasterization
        QPainterPath peakPath;
        QPainterPath rmsPath;
        peakPath.setFillRule(Qt::WindingFill);
        for (int bar = 0; bar < binCount; ++bar) {
          const qreal t = binCount > 1 ? static_cast<qreal>(bar) / static_cast<qreal>(binCount - 1) : 0.0;
          const qreal x = innerLeft + t * span;
          const qreal peak = std::clamp(static_cast<qreal>(clip.waveformPeaks[bar]), 0.0, 1.0);
          const qreal top = centerY - halfSpan * peak;
          const qreal bottom = centerY + halfSpan * peak;
          peakPath.moveTo(x, top);
          peakPath.lineTo(x, bottom);
          if (hasRms) {
            const qreal rms = std::clamp(static_cast<qreal>(clip.waveformRms[bar]), 0.0, 1.0);
            rmsPath.moveTo(x, centerY - halfSpan * rms);
            rmsPath.lineTo(x, centerY + halfSpan * rms);
          }
        }
        if (hasRms && !rmsPath.isEmpty()) {
          QColor rmsColor = waveformColor;
          rmsColor.setAlpha(90);
          p.strokePath(rmsPath, QPen(rmsColor, 1.0));
        }
        p.strokePath(peakPath, QPen(waveformColor, 1.0));
      } else {
        const int barCount = std::max(8, static_cast<int>(clipRect.width() / 10.0));
        const quint32 hashSeed = qHash(clip.clipId) ^ qHash(clip.title) ^
                                 static_cast<quint32>(clip.trackIndex * 131);
        for (int bar = 0; bar < barCount; ++bar) {
          const qreal t = barCount > 1 ? static_cast<qreal>(bar) / static_cast<qreal>(barCount - 1) : 0.0;
          const qreal x = clipRect.left() + 4.0 + t * (clipRect.width() - 8.0);
          const quint32 sample = (hashSeed >> (bar % 16)) ^ static_cast<quint32>(bar * 2654435761u);
          const qreal amplitude = 0.25 + 0.75 * (static_cast<qreal>(sample & 0xFFu) / 255.0);
          const qreal top = centerY - halfSpan * amplitude;
          const qreal bottom = centerY + halfSpan * amplitude;
          p.setPen(QPen((bar % 3 == 0) ? waveformColor : waveformSoft, 1.0));
          p.drawLine(QPointF(x, top), QPointF(x, bottom));
        }
      }
    }

    if (clip.kind == TrackClipVisual::Kind::Audio && clipRect.width() > 20.0 &&
        (clip.audioFadeInFrames > 0.0 || clip.audioFadeOutFrames > 0.0 ||
         isSelected || isHovered)) {
      const qreal usableWidth = std::max<qreal>(1.0, clipRect.width() - 8.0);
      const qreal fadeInWidth = std::clamp(
          static_cast<qreal>(clip.audioFadeInFrames / std::max(1.0, clip.durationFrame)) * usableWidth,
          0.0, usableWidth);
      const qreal fadeOutWidth = std::clamp(
          static_cast<qreal>(clip.audioFadeOutFrames / std::max(1.0, clip.durationFrame)) * usableWidth,
          0.0, usableWidth);
      const qreal left = clipRect.left() + 4.0;
      const qreal right = clipRect.right() - 4.0;
      const qreal low = clipRect.bottom() - 3.0;
      const qreal high = clipRect.top() + 3.0;
      QColor fadeColor = isSelected ? theme.accent.lighter(145) : theme.text;
      fadeColor.setAlpha(210);
      p.setPen(QPen(fadeColor, 1.25));
      if (fadeInWidth > 0.0) {
        p.drawLine(QPointF(left, low), QPointF(left + fadeInWidth, high));
      }
      if (fadeOutWidth > 0.0) {
        p.drawLine(QPointF(right - fadeOutWidth, high), QPointF(right, low));
      }
      if (isSelected || isHovered) {
        p.setBrush(theme.accent);
        p.setPen(QPen(theme.background, 1.0));
        p.drawEllipse(QPointF(left + fadeInWidth, high), 4.0, 4.0);
        p.drawEllipse(QPointF(right - fadeOutWidth, high), 4.0, 4.0);
      }
    }
  }

  QSet<LayerID> highlightedTransitionSources;
  for (int clipIndex = 0; clipIndex < impl_->clips_.size(); ++clipIndex) {
    const auto& transition = impl_->clips_[clipIndex];
    if (transition.kind != TrackClipVisual::Kind::Transition ||
        (!transition.selected && clipIndex != impl_->hoverClipIndex_)) {
      continue;
    }
    for (const LayerID& sourceLayerId : transition.transitionSourceLayerIds) {
      highlightedTransitionSources.insert(sourceLayerId);
    }
  }
  if (!highlightedTransitionSources.isEmpty()) {
    for (const int clipIndex : visibleClipIndices) {
      if (clipIndex < 0 || clipIndex >= impl_->clips_.size()) continue;
      const auto& sourceClip = impl_->clips_[clipIndex];
      if (sourceClip.kind == TrackClipVisual::Kind::Transition ||
          !highlightedTransitionSources.contains(sourceClip.layerId)) {
        continue;
      }
      const QRectF sourceRect = clipRectFor(
          sourceClip, impl_->trackHeights_, impl_->trackTops_, ppf,
          xOffset, yOffset);
      if (!sourceRect.isValid() ||
          !sourceRect.intersects(QRectF(fullRect))) continue;
      QColor highlight = theme.accent.lighter(145);
      highlight.setAlpha(225);
      p.setPen(QPen(highlight, 2.0));
      p.setBrush(Qt::NoBrush);
      p.drawRoundedRect(sourceRect.adjusted(1.0, 1.0, -1.0, -1.0), 3.0, 3.0);
    }
  }

  // Keyframe markers.
  QVector<int> currentFrameKeyframeCountsByTrack(impl_->trackHeights_.size(), 0);
  for (const int markerIndex : visibleMarkerIndices) {
    if (markerIndex < 0 || markerIndex >= impl_->keyframeMarkers_.size()) {
      continue;
    }
    const auto &marker = impl_->keyframeMarkers_[markerIndex];
    if (marker.trackIndex >= 0 &&
        marker.trackIndex < currentFrameKeyframeCountsByTrack.size()) {
      if (markerAtCurrentFrame(marker, impl_->currentFrame_)) {
        ++currentFrameKeyframeCountsByTrack[marker.trackIndex];
      }
    }
  }

  for (const int trackIndex : impl_->selectedMarkerTracks_) {
    if (trackIndex < 0 || trackIndex >= impl_->trackHeights_.size()) {
      continue;
    }
    const int trackTop = impl_->trackTops_.value(trackIndex);
    const int trackH = impl_->trackHeights_[trackIndex];
    const int keyframeCount = impl_->keyframeCountsByTrack_.value(trackIndex, 0);
    const int currentFrameKeyframeCount =
        currentFrameKeyframeCountsByTrack.value(trackIndex, 0);
    const QRectF laneRect(
        0.0, trackTop + 2.0 - yOffset, static_cast<qreal>(width()),
        std::max(8, trackH - 4));
    if (!dirtyRect.intersects(laneRect.toAlignedRect().adjusted(0, -2, 0, 2))) {
      continue;
    }
    QColor laneFill = theme.accent;
    laneFill.setAlpha(24);
    p.fillRect(laneRect, laneFill);
    p.setPen(QPen(theme.accent.lighter(110), 1.0));
    p.drawLine(QPointF(laneRect.left(), laneRect.top() + 0.5),
               QPointF(laneRect.right(), laneRect.top() + 0.5));
    p.drawLine(QPointF(laneRect.left(), laneRect.bottom() - 0.5),
               QPointF(laneRect.right(), laneRect.bottom() - 0.5));

    if (keyframeCount > 0) {
      QString badgeText = keyframeCount == 1
                              ? QStringLiteral("1 key")
                              : QStringLiteral("%1 keys").arg(keyframeCount);
      if (currentFrameKeyframeCount > 0) {
        badgeText += QStringLiteral(" | Current");
      }
      const QFontMetrics fm = p.fontMetrics();
      const int badgeW = std::min(110, std::max(52, fm.horizontalAdvance(badgeText) + 14));
      const QRect badgeRect(fullRect.width() - badgeW - 10,
                            static_cast<int>(std::round(trackTop + 5.0 - yOffset)),
                            badgeW, std::max(14, trackH - 10));
      QColor badgeBg = theme.background;
      badgeBg.setAlpha(175);
      QColor badgeBorder = theme.accent.lighter(120);
      badgeBorder.setAlpha(160);
      QColor badgeTextColor = theme.accent.lighter(145);
      if (currentFrameKeyframeCount > 0) {
        badgeBorder = theme.accent.lighter(140);
        badgeBorder.setAlpha(220);
        badgeTextColor = theme.text.lighter(150);
      }
      p.setPen(QPen(badgeBorder, 1.0));
      p.setBrush(badgeBg);
      p.drawRoundedRect(badgeRect, 4, 4);
      p.setPen(badgeTextColor);
      p.drawText(badgeRect.adjusted(7, 0, -7, 0),
                 Qt::AlignVCenter | Qt::AlignLeft, badgeText);
    }
  }

  const bool miniEditorEnabled =
      property("timelineMiniEditorEnabled").toBool();
  LayerID miniEditorLayerId = impl_->contextLayerId_;
  QString miniEditorPropertyPath = impl_->contextPropertyPath_.trimmed();
  if (miniEditorPropertyPath.isEmpty()) {
    for (const int markerIndex : visibleMarkerIndices) {
      if (markerIndex < 0 || markerIndex >= impl_->keyframeMarkers_.size()) {
        continue;
      }
      const auto &marker = impl_->keyframeMarkers_[markerIndex];
      if (!marker.selected) {
        continue;
      }
      miniEditorLayerId = marker.layerId;
      miniEditorPropertyPath = marker.propertyPath.trimmed();
      break;
    }
  }
  QVector<KeyframeMarkerVisual> miniEditorMarkers;
  if (miniEditorEnabled && !miniEditorLayerId.isNil() &&
      !miniEditorPropertyPath.isEmpty()) {
    miniEditorMarkers.reserve(visibleMarkerIndices.size());
    for (const int markerIndex : visibleMarkerIndices) {
      if (markerIndex < 0 || markerIndex >= impl_->keyframeMarkers_.size()) {
        continue;
      }
      const auto &marker = impl_->keyframeMarkers_[markerIndex];
      if (marker.layerId == miniEditorLayerId &&
          marker.propertyPath.trimmed() == miniEditorPropertyPath) {
        miniEditorMarkers.push_back(marker);
      }
    }
  }
  const QVector<KeyframeConnectionSegment> connectionSegments =
      collectKeyframeConnectionSegments(miniEditorMarkers,
                                        impl_->trackHeights_, impl_->trackTops_,
                                        ppf, xOffset, yOffset);
  for (const auto &segment : connectionSegments) {
    if (!shouldDrawConnectionSegment(segment, ppf, dirtyRect)) {
      continue;
    }
    const qreal lineWidth = std::clamp(2.2 + ppf * 0.06, 2.2, 4.0);
    QPainterPath curvePath;
    curvePath.moveTo(segment.from);
    curvePath.cubicTo(segment.control1, segment.control2, segment.to);
    p.setPen(QPen(segment.color, lineWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.strokePath(curvePath, p.pen());
  }

  if (!impl_->audioAutomationPairs_.isEmpty()) {
    ArtifactCompositionPtr automationComposition;
    if (auto *projectService = ArtifactProjectService::instance()) {
      automationComposition = projectService->currentComposition().lock();
    }
    const int64_t frameScale = timelineFrameRateScale(automationComposition);
    if (automationComposition && frameScale > 0) {
      LayerID cachedLayerId;
      QString cachedPropertyPath;
      ArtifactAbstractLayerPtr cachedLayer;
      ArtifactCore::AbstractPropertyPtr cachedProperty;
      for (const auto &pair : impl_->audioAutomationPairs_) {
        if (pair.first < 0 || pair.second < 0 ||
            pair.first >= impl_->keyframeMarkers_.size() ||
            pair.second >= impl_->keyframeMarkers_.size()) {
          continue;
        }
        const auto &fromMarker = impl_->keyframeMarkers_[pair.first];
        const auto &toMarker = impl_->keyframeMarkers_[pair.second];
        const QString &path = fromMarker.propertyPath;
        double minValue = 0.0;
        double maxValue = 0.0;
        if (path == QStringLiteral("audio.volume")) {
          minValue = 0.0;
          maxValue = 2.0;
        } else if (path == QStringLiteral("audio.pan")) {
          minValue = -1.0;
          maxValue = 1.0;
        } else if (path == QStringLiteral("audio.clipGainDb")) {
          minValue = -60.0;
          maxValue = 12.0;
        } else {
          continue;
        }
        const qreal fromX = fromMarker.frame * ppf - xOffset;
        const qreal toX = toMarker.frame * ppf - xOffset;
        if (std::max(fromX, toX) < dirtyRect.left() - 2.0 ||
            std::min(fromX, toX) > dirtyRect.right() + 2.0) {
          continue;
        }
        if (cachedLayerId != fromMarker.layerId ||
            cachedPropertyPath != path) {
          cachedLayerId = fromMarker.layerId;
          cachedPropertyPath = path;
          cachedLayer = automationComposition->layerById(cachedLayerId);
          cachedProperty = cachedLayer ? cachedLayer->getProperty(path)
                                       : ArtifactCore::AbstractPropertyPtr{};
        }
        if (!cachedProperty || !cachedProperty->isAnimatable()) {
          continue;
        }
        const int trackHeight =
            impl_->trackHeights_.value(fromMarker.trackIndex, kDefaultTrackHeight);
        const int trackTop = trackTopAt(
            impl_->trackTops_, impl_->trackHeights_, fromMarker.trackIndex);
        const int sampleCount = std::clamp(
            static_cast<int>(std::ceil(std::abs(toX - fromX) / 16.0)),
            2, 24);
        QPointF points[25];
        for (int sample = 0; sample <= sampleCount; ++sample) {
          const double t = static_cast<double>(sample) / sampleCount;
          const double frame = fromMarker.frame +
              (toMarker.frame - fromMarker.frame) * t;
          double value = sample == 0 ? fromMarker.value.toDouble()
              : sample == sampleCount ? toMarker.value.toDouble()
              : cachedProperty->interpolateValue(RationalTime(
                    static_cast<qint64>(std::llround(frame)), frameScale))
                    .toDouble();
          if (!std::isfinite(value)) {
            value = fromMarker.value.toDouble();
          }
          const double normalized = std::clamp(
              (value - minValue) / (maxValue - minValue), 0.0, 1.0);
          const double mappedY = trackTop - yOffset + trackHeight - 6.0 -
                                 normalized * (trackHeight - 12.0);
          points[sample] = QPointF(frame * ppf - xOffset, mappedY);
        }
        QColor curveColor = path == QStringLiteral("audio.pan")
            ? QColor(245, 183, 88) : theme.accent.lighter(125);
        curveColor.setAlpha(fromMarker.selectedLayer ? 220 : 175);
        p.setPen(QPen(curveColor, fromMarker.selectedLayer ? 2.0 : 1.5,
                      Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(points, sampleCount + 1);
      }
    }
  }

  const auto *timelineSettings = ArtifactCore::ArtifactAppSettings::instance();
  const bool timelineGhostingEnabled =
      timelineSettings && timelineSettings->timelineGhostingEnabled();
  const int timelineGhostFrameCount =
      timelineSettings ? timelineSettings->timelineGhostingFrameCount() : 3;
  const qreal timelineGhostOpacity =
      timelineSettings ? static_cast<qreal>(timelineSettings->timelineGhostingOpacity()) / 100.0
                       : 0.18;
  if (timelineGhostingEnabled && timelineGhostFrameCount > 0) {
    const qreal ghostRadius = 1.0 + static_cast<qreal>(timelineGhostFrameCount);
    for (const int markerIndex : visibleMarkerIndices) {
      if (markerIndex < 0 || markerIndex >= impl_->keyframeMarkers_.size()) {
        continue;
      }
      const auto &marker = impl_->keyframeMarkers_[markerIndex];
      if (marker.trackIndex < 0 ||
          marker.trackIndex >= impl_->trackHeights_.size()) {
        continue;
      }
      const qreal distance = std::abs(marker.frame - impl_->currentFrame_);
      if (distance <= 0.001 || distance > static_cast<qreal>(timelineGhostFrameCount)) {
        continue;
      }
      const QPointF center =
          markerCenterFor(marker, impl_->trackHeights_, impl_->trackTops_, ppf,
                          xOffset, yOffset);
      if (!dirtyRect.adjusted(-8, -8, 8, 8).contains(center.toPoint())) {
        continue;
      }
      const qreal fade = std::clamp(
          1.0 - (distance / static_cast<qreal>(timelineGhostFrameCount + 1)), 0.0, 1.0);
      QColor ghostColor = marker.selectedLayer ? theme.accent : marker.color;
      ghostColor.setAlphaF(std::clamp(timelineGhostOpacity * fade, 0.04, 0.28));
      const int size = marker.selectedLayer ? (marker.laneCount > 1 ? 5 : 6)
                                            : (marker.laneCount > 1 ? 4 : 5);
      const QRectF ghostRect(center.x() - size, center.y() - size, size * 2.0,
                             size * 2.0);
      const QPolygonF ghostShape =
          keyframeShapePolygon(ghostRect, marker.interpolation);
      p.setPen(QPen(ghostColor.lighter(115), marker.selected ? 1.5 : 1.1));
      p.setBrush(Qt::NoBrush);
      p.drawPolygon(ghostShape);
      p.setPen(Qt::NoPen);
      p.setBrush(ghostColor);
      p.drawEllipse(center, ghostRadius, ghostRadius);
    }
  }

  for (const int trackIndex : impl_->selectedKeyframeTracks_) {
    if (trackIndex < 0 || trackIndex >= impl_->trackHeights_.size()) {
      continue;
    }
    const int trackTop = impl_->trackTops_.value(trackIndex);
    const int trackH = impl_->trackHeights_[trackIndex];
    const QRectF laneRect(
        0.0, trackTop + 5.0 - yOffset, static_cast<qreal>(width()),
        std::max(4, trackH - 10));
    if (!dirtyRect.intersects(laneRect.toAlignedRect().adjusted(0, -2, 0, 2))) {
      continue;
    }
    QColor laneFill = theme.accent.lighter(120);
    laneFill.setAlpha(38);
    p.fillRect(laneRect, laneFill);
  }

  if (impl_->draggingMarker_) {
    const double targetFrame = std::clamp(
        impl_->dragMarkerTargetFrame_, 0.0,
        std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)));
    const qreal targetX = static_cast<qreal>(targetFrame * ppf - xOffset);
    if (targetX >= dirtyRect.left() - 12 && targetX <= dirtyRect.right() + 12) {
      QColor guideColor = theme.accent.lighter(135);
      guideColor.setAlpha(180);
      p.setPen(QPen(guideColor, 1.25 * Accessibility::contrastScale(), Qt::DashLine));
      p.drawLine(QPointF(targetX, 0.0), QPointF(targetX, static_cast<qreal>(height())));
      if (!impl_->dragMarkerSnapLabel_.isEmpty()) {
        const QString label = impl_->dragMarkerSnapLabel_;
        const QFontMetrics fm = p.fontMetrics();
        const int labelW = fm.horizontalAdvance(label) + 12;
        const int labelX = std::clamp(
            static_cast<int>(std::round(targetX + 8.0)), 8,
            std::max(8, width() - labelW - 8));
        const QRect labelRect(labelX, 6, labelW, fm.height() + 6);
        QColor labelBg = theme.background;
        labelBg.setAlpha(200);
        p.setPen(QPen(guideColor.darker(120), Accessibility::contrastScale()));
        p.setBrush(labelBg);
        p.drawRoundedRect(labelRect, 4, 4);
        p.setPen(guideColor.lighter(145));
        p.drawText(labelRect.adjusted(6, 0, -6, 0),
                   Qt::AlignVCenter | Qt::AlignLeft, label);
      }
    }
    if (impl_->proportionalEditingEnabled_ &&
        impl_->dragMarkerSelectionIndices_.size() > 1) {
      QSet<int> trackIndices;
      trackIndices.reserve(impl_->dragMarkerSelectionIndices_.size());
      for (const int selectedIndex : impl_->dragMarkerSelectionIndices_) {
        if (selectedIndex < 0 ||
            selectedIndex >= impl_->keyframeMarkers_.size()) {
          continue;
        }
        trackIndices.insert(impl_->keyframeMarkers_[selectedIndex].trackIndex);
      }
      QVector<int> trackIndexList;
      trackIndexList.reserve(trackIndices.size());
      for (const int trackIndex : trackIndices) {
        trackIndexList.push_back(trackIndex);
      }
      drawTimelineProportionalGuide(
          p, dirtyRect, theme, impl_->trackHeights_, impl_->trackTops_,
          trackIndexList, ppf, xOffset, yOffset, impl_->dragMarkerOrigFrame_,
          impl_->proportionalEditRadius_);
    }
  }

  if (impl_->dragAreaIndex_ >= 0 &&
      impl_->dragAreaPart_ != KeyframeAreaHitPart::None &&
      impl_->proportionalEditingEnabled_ &&
      impl_->dragAreaSelectionIndices_.size() > 2) {
    QSet<int> trackIndices;
    trackIndices.reserve(impl_->dragAreaSelectionIndices_.size());
    for (const int selectedIndex : impl_->dragAreaSelectionIndices_) {
      if (selectedIndex < 0 ||
          selectedIndex >= impl_->keyframeMarkers_.size()) {
        continue;
      }
      trackIndices.insert(impl_->keyframeMarkers_[selectedIndex].trackIndex);
    }
    QVector<int> trackIndexList;
    trackIndexList.reserve(trackIndices.size());
    for (const int trackIndex : trackIndices) {
      trackIndexList.push_back(trackIndex);
    }
    drawTimelineProportionalGuide(
        p, dirtyRect, theme, impl_->trackHeights_, impl_->trackTops_,
        trackIndexList, ppf, xOffset, yOffset, impl_->dragAreaPivotFrame_,
        impl_->proportionalEditRadius_);
  }

  const auto &keyframeAreas = impl_->ensureKeyframeAreaCache();
  for (int i = 0; i < keyframeAreas.size(); ++i) {
    const auto &area = keyframeAreas[i];
    if (!dirtyRect.intersects(area.bodyRect.toAlignedRect().adjusted(-2, -2, 2, 2))) {
      continue;
    }
    const bool isHovered = i == impl_->hoverAreaIndex_;
    const bool isSelected = area.startMarkerIndex >= 0 &&
                            area.startMarkerIndex < impl_->keyframeMarkers_.size() &&
                            impl_->keyframeMarkers_[area.startMarkerIndex].selected;
    QColor fill = keyframeAreaTintFor(area, theme);
    if (isSelected) {
      fill = theme.accent.lighter(145);
      fill.setAlpha(isHovered ? 122 : 78);
    } else if (isHovered) {
      fill.setAlpha(std::min(140, fill.alpha() + 24));
    }
    QColor border = isSelected ? theme.accent.lighter(138) : theme.border.lighter(112);
    border.setAlpha(isHovered ? 235 : 150);
    p.setPen(QPen(border, isHovered ? 2.0 : 1.0));
    p.setBrush(fill);
    p.drawRoundedRect(area.bodyRect, 3.0, 3.0);
    if (isSelected) {
      QColor innerGlow = theme.accent.lighter(160);
      innerGlow.setAlpha(isHovered ? 58 : 34);
      p.setPen(QPen(innerGlow, 1.0));
      p.setBrush(Qt::NoBrush);
      p.drawRoundedRect(area.bodyRect.adjusted(1.0, 1.0, -1.0, -1.0), 2.0, 2.0);
    }
    QColor edge = border;
    edge.setAlpha(220);
    p.setPen(QPen(edge, isHovered ? 2.4 : 2.0));
    p.drawLine(area.leftHandleRect.center().x(), area.bodyRect.top() + 2.0,
               area.leftHandleRect.center().x(), area.bodyRect.bottom() - 2.0);
    p.drawLine(area.rightHandleRect.center().x(), area.bodyRect.top() + 2.0,
               area.rightHandleRect.center().x(), area.bodyRect.bottom() - 2.0);
    if (isHovered) {
      QColor hoverGlow = theme.accent.lighter(150);
      hoverGlow.setAlpha(70);
      p.setPen(Qt::NoPen);
      p.setBrush(hoverGlow);
      p.drawRoundedRect(area.bodyRect.adjusted(-1.5, -1.5, 1.5, 1.5), 3.5, 3.5);
      QColor handleGlow = theme.text.lighter(150);
      handleGlow.setAlpha(80);
      p.setBrush(handleGlow);
      p.drawEllipse(QPointF(area.leftHandleRect.center().x(), area.bodyRect.center().y()), 2.2, 2.2);
      p.drawEllipse(QPointF(area.rightHandleRect.center().x(), area.bodyRect.center().y()), 2.2, 2.2);
    }
  }

  const int nearestMarkerIndex =
      impl_->nearestMarkerIndexForFrame(impl_->currentFrame_);

  for (const int markerIndex : visibleMarkerIndices) {
    if (markerIndex < 0 || markerIndex >= impl_->keyframeMarkers_.size()) {
      continue;
    }
    const auto &marker = impl_->keyframeMarkers_[markerIndex];
    if (marker.trackIndex < 0 ||
        marker.trackIndex >= impl_->trackHeights_.size()) {
      continue;
    }
    const QPointF center =
        markerCenterFor(marker, impl_->trackHeights_, impl_->trackTops_, ppf,
                        xOffset, yOffset);
    if (!dirtyRect.adjusted(-8, -8, 8, 8).contains(center.toPoint())) {
      continue;
    }
    const bool isHovered = markerIndex == impl_->hoverMarkerIndex_;
    const bool atCurrentFrame = markerAtCurrentFrame(marker, impl_->currentFrame_);
    const bool nearestToCurrent = markerIndex == nearestMarkerIndex;
    const int size = marker.selectedLayer ? (marker.laneCount > 1 ? 6 : 7)
                                          : (marker.laneCount > 1 ? 5 : 6);
    const QRectF diamondRect(center.x() - size, center.y() - size, size * 2.0,
                             size * 2.0);
    const QPolygonF markerShape =
        keyframeShapePolygon(diamondRect, marker.interpolation);
    if (marker.laneCount > 1) {
      QColor stackFill = marker.selectedLayer ? theme.accent.darker(135)
                                              : marker.color.darker(145);
      stackFill.setAlpha(marker.selected ? 170 : 115);
      QColor stackStroke = theme.background.darker(180);
      stackStroke.setAlpha(marker.selected ? 210 : 150);
      p.setPen(QPen(stackStroke, 0.8));
      p.setBrush(stackFill);
      p.drawPolygon(keyframeShapePolygon(
          diamondRect.translated(2.2, -2.2), marker.interpolation));
    }
    if (marker.selected) {
      p.setPen(QPen(isHovered ? QColor(255, 231, 166)
                              : QColor(225, 195, 108),
                    isHovered ? 1.6 : 1.2));
      p.setBrush(QColor(240, 213, 138));
      p.drawPolygon(markerShape);
    } else if (marker.selectedLayer) {
      p.setPen(QPen(isHovered ? QColor(240, 213, 138)
                              : QColor(151, 123, 52),
                    isHovered ? 1.4 : 1.0));
      p.setBrush(isHovered ? QColor(214, 181, 100) : marker.color);
      p.drawPolygon(markerShape);
    } else {
      p.setPen(QPen(isHovered ? QColor(240, 213, 138)
                               : QColor(126, 101, 40),
                    isHovered ? 1.4 : 1.0));
      p.setBrush(isHovered ? marker.color.lighter(115)
                           : (marker.eased ? marker.color.lighter(102)
                                           : marker.color));
      p.drawPolygon(markerShape);
    }
    if (isHovered && !marker.selected) {
      QColor hoverStroke(240, 213, 138, 150);
      p.setPen(QPen(hoverStroke, 1.0));
      p.setBrush(Qt::NoBrush);
      p.drawPolygon(markerShape);
    }
    if (marker.incomingEased || marker.outgoingEased) {
      const QColor leftColor =
          marker.incomingEased ? marker.color.lighter(128)
                               : marker.color.darker(140);
      const QColor rightColor =
          marker.outgoingEased ? marker.color.lighter(128)
                               : marker.color.darker(140);
      QColor leftFill = leftColor;
      QColor rightFill = rightColor;
      leftFill.setAlpha(marker.selected ? 255 : 230);
      rightFill.setAlpha(marker.selected ? 255 : 230);
      QPolygonF leftHalf;
      leftHalf << QPointF(diamondRect.center().x(), diamondRect.top())
               << QPointF(diamondRect.center().x(), diamondRect.bottom())
               << QPointF(diamondRect.left(), diamondRect.center().y());
      QPolygonF rightHalf;
      rightHalf << QPointF(diamondRect.center().x(), diamondRect.top())
                << QPointF(diamondRect.right(), diamondRect.center().y())
                << QPointF(diamondRect.center().x(), diamondRect.bottom());
      p.setPen(Qt::NoPen);
      p.setBrush(leftFill);
      p.drawPolygon(leftHalf);
      p.setBrush(rightFill);
      p.drawPolygon(rightHalf);
      QColor divider = marker.selectedLayer ? theme.accent.lighter(130)
                                            : theme.text.lighter(120);
      divider.setAlpha(marker.selected ? 200 : 140);
      p.setPen(QPen(divider, marker.selected ? 1.2 : 1.0));
      p.setBrush(Qt::NoBrush);
      p.drawLine(QPointF(diamondRect.center().x(), diamondRect.top() + 1.0),
                 QPointF(diamondRect.center().x(), diamondRect.bottom() - 1.0));
    }
    if (marker.labelColor.isValid()) {
      QColor labelColor = marker.labelColor;
      labelColor.setAlpha(marker.selected ? 255 : (marker.selectedLayer ? 220 : 200));
      const QRectF tagRect = diamondRect.adjusted(0.5, 0.5, -0.5, -0.5);
      const qreal tagHeight = std::max<qreal>(2.0, size * 0.22);
      const QRectF stripe(tagRect.left(), tagRect.top(), tagRect.width(), tagHeight);
      p.setPen(Qt::NoPen);
      p.setBrush(labelColor);
      p.drawRoundedRect(stripe, 1.2, 1.2);
      QColor outline = labelColor.darker(140);
      outline.setAlpha(marker.selected ? 210 : 150);
      p.setPen(QPen(outline, marker.selected ? 1.1 : 0.9));
      p.setBrush(Qt::NoBrush);
      p.drawRoundedRect(tagRect.adjusted(0.4, 0.4, -0.4, -0.4), 1.8, 1.8);
    }
    if (marker.soft) {
      // A hollow, dashed inset keeps provisional state visible even selected.
      p.setPen(QPen(theme.text, 1.0, Qt::DashLine));
      p.setBrush(theme.background);
      p.drawPolygon(keyframeShapePolygon(
          diamondRect.adjusted(2.0, 2.0, -2.0, -2.0), marker.interpolation));
    }
    if (marker.anchor != ArtifactCore::KeyFrame::Anchor::Absolute) {
      QColor anchorColor = marker.selected ? QColor(240, 213, 138)
                                           : QColor(198, 163, 75);
      anchorColor.setAlpha(marker.selected ? 255 : 220);
      p.setPen(QPen(anchorColor, marker.selected ? 1.6 : 1.25,
                    Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
      p.setBrush(Qt::NoBrush);
      const qreal y = diamondRect.bottom() + 2.2;
      if (marker.anchor == ArtifactCore::KeyFrame::Anchor::LockToIn) {
        const qreal halfWidth = diamondRect.width() * 0.3;
        p.drawLine(QPointF(center.x() - halfWidth, y),
                   QPointF(center.x() + halfWidth, y));
      } else {
        if (marker.anchor == ArtifactCore::KeyFrame::Anchor::LockToOut ||
            marker.anchor == ArtifactCore::KeyFrame::Anchor::StretchWithLayer) {
          p.drawLine(QPointF(diamondRect.right() + 1.0, y - 2.3),
                     QPointF(diamondRect.right() + 1.0, y + 2.3));
        }
        if (marker.anchor == ArtifactCore::KeyFrame::Anchor::StretchWithLayer) {
          p.drawLine(QPointF(diamondRect.left() - 1.0, y),
                     QPointF(diamondRect.right() + 1.0, y));
        }
      }
    }
    if (atCurrentFrame) {
      QColor coreFill = marker.selectedLayer ? theme.accent.lighter(165)
                                             : theme.text.lighter(150);
      coreFill.setAlpha(marker.selected ? 255 : 230);
      p.setPen(QPen(theme.background.darker(180), 1.0));
      p.setBrush(coreFill);
      p.drawEllipse(center, marker.selectedLayer ? 2.8 : 2.4,
                    marker.selectedLayer ? 2.8 : 2.4);
    }
    const bool isMiniEditorMarker =
        miniEditorEnabled && marker.layerId == miniEditorLayerId &&
        marker.propertyPath.trimmed() == miniEditorPropertyPath;
    if (isMiniEditorMarker && marker.bezier) {
      QColor bezierColor = marker.selectedLayer ? theme.accent.lighter(135)
                                                : marker.color.lighter(135);
      bezierColor.setAlpha(marker.selected ? 190 : 130);
      p.setPen(QPen(bezierColor, marker.selected ? 1.7 : 1.3));
      p.setBrush(Qt::NoBrush);
      p.drawRoundedRect(diamondRect.adjusted(-2.0, -2.0, 2.0, 2.0), 2, 2);
      // タンジェントハンドル描画（選択時のみ表示）
      if (marker.selected) {
        const double valueToPixelScale = std::max(2.0, static_cast<double>(
            impl_->trackHeights_.isEmpty() ? kDefaultTrackHeight : impl_->trackHeights_[marker.trackIndex])) * 0.25;
        auto drawHandle = [&](double handleFrameOffset, double handleValueOffset, QColor handleColor) {
          if (std::abs(handleFrameOffset) < 0.001 && std::abs(handleValueOffset) < 0.0001)
            return;
          const QPointF handlePos(
              center.x() + handleFrameOffset * ppf,
              center.y() - handleValueOffset * valueToPixelScale);
          // マーカー中心からハンドルへの接続線
          handleColor.setAlpha(marker.selected ? 160 : 90);
          p.setPen(QPen(handleColor, 0.8, Qt::DotLine));
          p.drawLine(center, handlePos);
          // ハンドルドット
          handleColor.setAlpha(marker.selected ? 220 : 140);
          p.setPen(QPen(handleColor.darker(120), 1.0));
          p.setBrush(handleColor);
          p.drawEllipse(handlePos, 3.5, 3.5);
        };
        if (marker.incomingBezier) {
          drawHandle(marker.inHandleFrameOffset, marker.inHandleValueOffset,
                     marker.color.lighter(130));
        }
        if (marker.outgoingBezier) {
          drawHandle(marker.outHandleFrameOffset, marker.outHandleValueOffset,
                     marker.color.lighter(130));
        }
      }
    }
    if (marker.roving) {
      QColor rovingColor = marker.selectedLayer ? theme.accent.lighter(140)
                                                : theme.text.lighter(145);
      rovingColor.setAlpha(marker.selected ? 180 : 120);
      p.setPen(QPen(rovingColor, marker.selected ? 1.6 : 1.2, Qt::DashLine));
      p.setBrush(Qt::NoBrush);
      p.drawEllipse(center, size + 5.0, size + 5.0);
      p.setPen(rovingColor);
      QFont badgeFont = p.font();
      badgeFont.setBold(true);
      badgeFont.setPointSizeF(std::max<qreal>(6.0, badgeFont.pointSizeF() - 1.5));
      p.setFont(badgeFont);
      const QRectF badgeRect(center.x() - 5.0, center.y() - 5.0, 10.0, 10.0);
      p.drawText(badgeRect, Qt::AlignCenter, QStringLiteral("R"));
    }
    if (nearestToCurrent && !atCurrentFrame && !marker.selected) {
      QColor guideColor = marker.selectedLayer ? theme.accent.lighter(135)
                                               : marker.color.lighter(120);
      guideColor.setAlpha(marker.selectedLayer ? 110 : 78);
      p.setPen(QPen(guideColor, marker.selectedLayer ? 1.6 : 1.2));
      p.setBrush(Qt::NoBrush);
      p.drawEllipse(center, size + 4.0, size + 4.0);
    }
  }

  if (impl_->marqueeSelecting_ && !impl_->marqueeSelectionRect_.isNull()) {
    QColor fill = theme.accent;
    fill.setAlpha(32);
    QColor stroke = theme.accent.lighter(120);
    stroke.setAlpha(180);
    p.setPen(QPen(stroke, 1.0, Qt::DashLine));
    p.setBrush(fill);
    p.drawRect(impl_->marqueeSelectionRect_);
  }

  if (impl_->hoverReadoutVisible_) {
    const int x = std::clamp(impl_->hoverReadoutPosition_.x(), 0,
                             std::max(0, width() - 1));
    QColor guideColor = theme.accent;
    guideColor.setAlpha(115);
    p.setPen(QPen(guideColor, 1.0, Qt::DashLine));
    p.drawLine(x, 0, x, height());

    const QFontMetrics readoutMetrics(p.font());
    const int readoutWidth = readoutMetrics.horizontalAdvance(impl_->hoverReadoutText_) + 12;
    const int readoutHeight = readoutMetrics.height() + 6;
    const int readoutX = x + readoutWidth + 8 <= width()
        ? x + 8
        : std::max(0, x - readoutWidth - 8);
    const QRect readoutRect(readoutX, 6, readoutWidth, readoutHeight);
    QColor readoutBackground = theme.background.darker(145);
    readoutBackground.setAlpha(235);
    p.setPen(QPen(theme.border, 1.0));
    p.setBrush(readoutBackground);
    p.drawRoundedRect(readoutRect, 3.0, 3.0);
    p.setPen(theme.text);
    p.drawText(readoutRect.adjusted(6, 0, -6, 0),
               Qt::AlignLeft | Qt::AlignVCenter, impl_->hoverReadoutText_);
  }

  drawPlayhead(p);
}

void ArtifactTimelineTrackPainterView::drawPlayhead(QPainter& p) const {
  const double ppf = impl_->pixelsPerFrame_;
  const double xOffset = impl_->horizontalOffset_;
  const double frame = impl_->currentFrame_;
  const qreal playheadX = static_cast<qreal>(frame * ppf - xOffset);
  if (playheadX < -12.0 || playheadX > width() + 12.0) {
    return;
  }

  const auto drawPlayheadProperty = property("timelineDrawPlayhead");
  if (drawPlayheadProperty.isValid() && !drawPlayheadProperty.toBool()) {
    return;
  }

  // Track view keeps the stem only so the playhead head is drawn once in the
  // timeline chrome instead of repeating in each pane.
  TimelinePlayheadDraw::drawPlayhead(
      p, playheadX, 0.0, static_cast<qreal>(height()) - 1.0, false);
}

void ArtifactTimelineTrackPainterView::mousePressEvent(QMouseEvent *event) {
  if (event->button() == Qt::MiddleButton) {
    handleNavigationPan(event->button(), event->position(), event->buttons(),
                        event->modifiers());
    event->accept();
    return;
  }

  if (event->button() == Qt::LeftButton) {
    setFocus(Qt::MouseFocusReason);
    impl_->pendingBackgroundPress_ = false;
    impl_->marqueeSelecting_ = false;
    impl_->marqueeSelectionRect_ = QRect();
    impl_->marqueeAnchorSelectionKeys_.clear();
    impl_->pendingMarkerSingleClick_ = false;
    impl_->pendingMarkerSingleClickKey_.clear();
    impl_->pendingMarkerSingleClickLabel_.clear();
    impl_->pendingMarkerSingleClickFrame_ = 0.0;
    const double mouseX = event->position().x();
    const double mouseY = event->position().y();

    if (impl_->activeTool_ == ToolType::ScrubPreview &&
        !(event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier))) {
      impl_->scrubDragging_ = true;
      impl_->scrubLastFrame_ = impl_->currentFrame_;
      setCursor(Qt::ClosedHandCursor);
      if (auto* playback = ArtifactPlaybackService::instance()) {
        if (playback->isPlaying()) {
          playback->pause();
        }
      }
      event->accept();
      return;
    }

    // Composition marker drag: grabbing a marker at the top ruler moves it.
    if (mouseY <= 16.0 && impl_->pixelsPerFrame_ > 0.0) {
      for (int ci = 0; ci < impl_->compositionMarkers_.size(); ++ci) {
        const double markerX =
            impl_->compositionMarkers_[ci].frame * impl_->pixelsPerFrame_ -
            impl_->horizontalOffset_;
        if (std::abs(mouseX - markerX) <= 6.0) {
          impl_->draggingCompositionMarker_ = true;
          impl_->dragCompositionMarkerIndex_ = ci;
          impl_->dragCompositionMarkerOrigFrame_ = static_cast<int64_t>(
              std::llround(impl_->compositionMarkers_[ci].frame));
          setCursor(Qt::SizeAllCursor);
          event->accept();
          return;
        }
      }
    }

    // Layer marker drag: grabbing a marker on a layer row moves it.
    if (impl_->pixelsPerFrame_ > 0.0) {
      for (int li = 0; li < impl_->layerMarkers_.size(); ++li) {
        const auto& lm = impl_->layerMarkers_[li];
        if (lm.trackIndex < 0 ||
            lm.trackIndex >= impl_->trackTops_.size()) {
          continue;
        }
        const int rowTop =
            trackTopAt(impl_->trackTops_, impl_->trackHeights_,
                       lm.trackIndex) -
            static_cast<int>(std::round(impl_->verticalOffset_));
        const int rowH =
            (lm.trackIndex >= 0 &&
             lm.trackIndex < impl_->trackHeights_.size())
                ? impl_->trackHeights_[lm.trackIndex]
                : kDefaultTrackHeight;
        const double markerX = lm.frame * impl_->pixelsPerFrame_ -
                               impl_->horizontalOffset_;
        if (std::abs(mouseX - markerX) <= 6.0 && mouseY >= rowTop &&
            mouseY <= rowTop + rowH) {
          impl_->draggingLayerMarker_ = true;
          impl_->dragLayerMarkerIndex_ = li;
          impl_->dragLayerMarkerLayerId_ = lm.layerId;
          impl_->dragLayerMarkerOrigFrame_ =
              static_cast<int64_t>(std::llround(lm.frame));
          setCursor(Qt::SizeAllCursor);
          event->accept();
          return;
        }
      }
    }

    // Audio fade endpoints are editable directly on the existing fade ramp.
    // Resolve them before generic clip/keyframe hits so the ramp is a clear target.
    for (int clipIndex = 0; clipIndex < impl_->clips_.size(); ++clipIndex) {
      const auto &clip = impl_->clips_[clipIndex];
      if (clip.kind != TrackClipVisual::Kind::Audio ||
          clip.trackIndex < 0 || clip.trackIndex >= impl_->trackHeights_.size()) {
        continue;
      }
      const double clipLeft = clip.startFrame * impl_->pixelsPerFrame_ -
                              impl_->horizontalOffset_;
      const double clipRight = clipLeft +
          std::max(2.0, clip.durationFrame * impl_->pixelsPerFrame_);
      const double rowTop = trackTopAt(impl_->trackTops_, impl_->trackHeights_,
                                       clip.trackIndex);
      const double rowHeight = impl_->trackHeights_[clip.trackIndex];
      const double barHeight = std::max(8.0, rowHeight - 4.0);
      const QRectF clipRect(clipLeft,
                            rowTop + (rowHeight - barHeight) * 0.5 -
                                impl_->verticalOffset_,
                            clipRight - clipLeft, barHeight);
      if (clipRect.width() <= 20.0 || !clipRect.contains(mouseX, mouseY)) {
        continue;
      }
      const double usableWidth = std::max(1.0, clipRect.width() - 8.0);
      const double left = clipRect.left() + 4.0;
      const double right = clipRect.right() - 4.0;
      const double peakY = clipRect.top() + 3.0;
      const double fadeInWidth = std::clamp(
          clip.audioFadeInFrames / std::max(1.0, clip.durationFrame) * usableWidth,
          0.0, usableWidth);
      const double fadeOutWidth = std::clamp(
          clip.audioFadeOutFrames / std::max(1.0, clip.durationFrame) * usableWidth,
          0.0, usableWidth);
      const QPointF fadeInHandle(left + fadeInWidth, peakY);
      const QPointF fadeOutHandle(right - fadeOutWidth, peakY);
      const auto withinHandle = [&](const QPointF &handle) {
        const double dx = mouseX - handle.x();
        const double dy = mouseY - handle.y();
        return dx * dx + dy * dy <= 64.0;
      };
      const bool hitFadeIn = withinHandle(fadeInHandle);
      const bool hitFadeOut = withinHandle(fadeOutHandle);
      if (!hitFadeIn && !hitFadeOut) {
        continue;
      }
      impl_->audioFadeDragClipIndex_ = clipIndex;
      impl_->audioFadeDragIn_ = hitFadeIn &&
          (!hitFadeOut || mouseX <= (fadeInHandle.x() + fadeOutHandle.x()) * 0.5);
      impl_->audioFadeDragging_ = false;
      impl_->audioFadeDragStartPoint_ = event->position().toPoint();
      impl_->audioFadeDragOrigFrames_ = impl_->audioFadeDragIn_
          ? clip.audioFadeInFrames : clip.audioFadeOutFrames;
      setCursor(Qt::SizeHorCursor);
      event->accept();
      return;
    }

    const auto markerHit =
        hitTestMarkers(impl_->keyframeMarkers_, impl_->trackHeights_,
                       impl_->trackTops_, mouseX, mouseY,
                       impl_->pixelsPerFrame_, impl_->horizontalOffset_,
                       impl_->verticalOffset_);
    const auto keyframeAreas = impl_->ensureKeyframeAreaCache();
    const auto areaHit = hitTestKeyframeAreas(keyframeAreas, mouseX, mouseY);
    if (markerHit.markerIndex >= 0) {
      const auto &marker = impl_->keyframeMarkers_[markerHit.markerIndex];
      // ハンドルヒットテスト（選択済みのベジェマーカーに対して）
      const bool miniEditorEnabled =
          property("timelineMiniEditorEnabled").toBool();
      const bool isMiniEditorMarker =
          miniEditorEnabled && marker.layerId == impl_->contextLayerId_ &&
          marker.propertyPath.trimmed() == impl_->contextPropertyPath_.trimmed();
      if (isMiniEditorMarker && marker.selected &&
          (marker.incomingBezier || marker.outgoingBezier)) {
        const double ppf = impl_->pixelsPerFrame_;
        const QPointF center = markerCenterFor(
            marker, impl_->trackHeights_, impl_->trackTops_, ppf,
            impl_->horizontalOffset_, impl_->verticalOffset_);
        const double valueToPixelScale = std::max(2.0, static_cast<double>(
            impl_->trackHeights_.isEmpty() ? kDefaultTrackHeight
            : impl_->trackHeights_[marker.trackIndex])) * 0.25;
        const double handleHitRadius = 8.0;
        auto checkHandle = [&](double hFrameOffset, double hValueOffset, bool incoming) -> bool {
          if (std::abs(hFrameOffset) < 0.001 && std::abs(hValueOffset) < 0.0001)
            return false;
          const QPointF handlePos(
              center.x() + hFrameOffset * ppf,
              center.y() - hValueOffset * valueToPixelScale);
          const double dx = mouseX - handlePos.x();
          const double dy = mouseY - handlePos.y();
          if (dx * dx + dy * dy <= handleHitRadius * handleHitRadius) {
            impl_->dragHandleMarkerIndex_ = markerHit.markerIndex;
            impl_->dragHandleIncoming_ = incoming;
            impl_->dragHandleOrigFrameOffset_ = hFrameOffset;
            impl_->dragHandleOrigValueOffset_ = hValueOffset;
            impl_->draggingHandle_ = false;
            setCursor(Qt::CrossCursor);
            update();
            return true;
          }
          return false;
        };
        if (marker.incomingBezier &&
            checkHandle(marker.inHandleFrameOffset, marker.inHandleValueOffset, true)) {
          event->accept();
          return;
        }
        if (marker.outgoingBezier &&
            checkHandle(marker.outHandleFrameOffset, marker.outHandleValueOffset, false)) {
          event->accept();
          return;
        }
      }
      const double frame =
          std::clamp(marker.frame, 0.0,
                     std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)));
      const QString key =
          keyframeSelectionKey(marker.layerId, marker.propertyPath,
                               static_cast<qint64>(std::llround(marker.frame)));
      const bool clickedWasSelected = impl_->selectedMarkerKeys_.contains(key);
      const int previousSelectionCount = impl_->selectedMarkerKeys_.size();
      bool selectionChanged = false;
      enum class MarkerSelectionAction {
        None,
        Replace,
        Add,
        ToggleOff,
      };
      MarkerSelectionAction selectionAction = MarkerSelectionAction::None;
      if (event->modifiers() & Qt::ControlModifier) {
        QSet<QString> nextSelection = impl_->selectedMarkerKeys_;
        if (nextSelection.contains(key)) {
          nextSelection.remove(key);
          selectionAction = MarkerSelectionAction::ToggleOff;
        } else {
          nextSelection.insert(key);
          selectionAction = MarkerSelectionAction::Add;
        }
        selectionChanged =
            applyMarkerSelectionSet(impl_->keyframeMarkers_,
                                    impl_->selectedMarkerKeys_, nextSelection);
      } else if (event->modifiers() & Qt::ShiftModifier) {
        QSet<QString> nextSelection = impl_->selectedMarkerKeys_;
        nextSelection.insert(key);
        selectionAction = MarkerSelectionAction::Add;
        selectionChanged =
            applyMarkerSelectionSet(impl_->keyframeMarkers_,
                                    impl_->selectedMarkerKeys_, nextSelection);
      } else {
        if (!clickedWasSelected) {
          QSet<QString> nextSelection;
          nextSelection.insert(key);
          selectionAction = MarkerSelectionAction::Replace;
          selectionChanged =
              applyMarkerSelectionSet(impl_->keyframeMarkers_,
                                      impl_->selectedMarkerKeys_, nextSelection);
        }
      }
      if (selectionChanged ||
          impl_->selectedMarkerKeys_.size() != previousSelectionCount) {
        impl_->rebuildMarkerCaches();
        keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
      }
      if (selectionChanged) {
        QString debugAction;
        switch (selectionAction) {
        case MarkerSelectionAction::Replace:
          debugAction = QStringLiteral("Selected");
          break;
        case MarkerSelectionAction::Add:
          debugAction = QStringLiteral("Added");
          break;
        case MarkerSelectionAction::ToggleOff:
          debugAction = QStringLiteral("Deselected");
          break;
        case MarkerSelectionAction::None:
        default:
          break;
        }
        if (!debugAction.isEmpty()) {
          timelineDebugMessage(
              QStringLiteral("%1 keyframe at F%2 for %3")
                  .arg(debugAction)
                  .arg(QString::number(frame, 'f', 1))
                  .arg(marker.label));
        }
      }
      clipSelected(QString(), marker.layerId);
      update();
      const bool modifiedSelection =
          event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier);
      if (!modifiedSelection && impl_->selectedMarkerKeys_.contains(key)) {
        auto *svc = ArtifactProjectService::instance();
        const auto composition = svc ? svc->currentComposition().lock()
                                     : ArtifactCompositionPtr{};
        const bool keepGroupForPotentialDrag =
            clickedWasSelected && impl_->selectedMarkerKeys_.size() > 1;
        impl_->dragMarkerIndex_ = markerHit.markerIndex;
        impl_->dragMarkerStartPoint_ = event->position().toPoint();
        impl_->dragMarkerOrigFrame_ = marker.frame;
        impl_->dragMarkerLastPaintFrame_ = std::numeric_limits<qint64>::min();
        impl_->dragMarkerSelectionIndices_ =
            selectedMarkerIndices(impl_->keyframeMarkers_);
        impl_->dragMarkerSelectionOrigFrames_.clear();
        impl_->dragMarkerSelectionOrigFrames_.reserve(
            impl_->dragMarkerSelectionIndices_.size());
        impl_->dragMarkerSelectionOrigValues_.clear();
        impl_->dragMarkerSelectionOrigValues_.reserve(
            impl_->dragMarkerSelectionIndices_.size());
        impl_->dragMarkerSelectionOrigTypes_.clear();
        impl_->dragMarkerSelectionOrigTypes_.reserve(
            impl_->dragMarkerSelectionIndices_.size());
        impl_->dragMarkerBeforeSnapshots_.clear();
        for (const int selectedIndex : impl_->dragMarkerSelectionIndices_) {
          if (selectedIndex < 0 ||
              selectedIndex >= impl_->keyframeMarkers_.size()) {
            impl_->dragMarkerSelectionOrigFrames_.push_back(0.0);
            impl_->dragMarkerSelectionOrigValues_.push_back(QVariant());
            impl_->dragMarkerSelectionOrigTypes_.push_back(std::nullopt);
            continue;
          }
          impl_->dragMarkerSelectionOrigFrames_.push_back(
              impl_->keyframeMarkers_[selectedIndex].frame);
          impl_->dragMarkerSelectionOrigValues_.push_back(
              impl_->keyframeMarkers_[selectedIndex].value);
          std::optional<ArtifactCore::PropertyType> propertyType;
          if (composition) {
            const auto &selectedMarker = impl_->keyframeMarkers_[selectedIndex];
            const auto layer = composition->layerById(selectedMarker.layerId);
            if (layer) {
              const auto property = findLayerPropertyByPath(layer, selectedMarker.propertyPath);
              if (property) {
                propertyType = property->getType();
              }
            }
          }
          impl_->dragMarkerSelectionOrigTypes_.push_back(propertyType);
        }
        if (composition) {
          QVector<KeyframePropertyRef> dragRefs;
          dragRefs.reserve(impl_->dragMarkerSelectionIndices_.size());
          for (const int selectedIndex : impl_->dragMarkerSelectionIndices_) {
            if (selectedIndex < 0 ||
                selectedIndex >= impl_->keyframeMarkers_.size()) {
              continue;
            }
            const auto &selectedMarker = impl_->keyframeMarkers_[selectedIndex];
            dragRefs.push_back({selectedMarker.layerId, selectedMarker.propertyPath});
          }
          impl_->dragMarkerBeforeSnapshots_ =
              captureKeyframePropertySnapshots(composition, dragRefs);
        }
        impl_->dragMarkerValueChanged_ = false;
        if (keepGroupForPotentialDrag) {
          impl_->pendingMarkerSingleClick_ = true;
          impl_->pendingMarkerSingleClickKey_ = key;
          impl_->pendingMarkerSingleClickLabel_ = marker.label;
          impl_->pendingMarkerSingleClickFrame_ = frame;
        }
        impl_->draggingMarker_ = false;
      } else {
        impl_->dragMarkerIndex_ = -1;
        impl_->dragMarkerSelectionIndices_.clear();
        impl_->dragMarkerSelectionOrigFrames_.clear();
        impl_->pendingMarkerSingleClick_ = false;
        impl_->pendingMarkerSingleClickKey_.clear();
        impl_->pendingMarkerSingleClickLabel_.clear();
        impl_->pendingMarkerSingleClickFrame_ = 0.0;
        impl_->draggingMarker_ = false;
      }
      event->accept();
      return;
    }
    if (areaHit.areaIndex >= 0 && areaHit.areaIndex < keyframeAreas.size()) {
      const auto &area = keyframeAreas[areaHit.areaIndex];
      QSet<QString> nextSelection = impl_->selectedMarkerKeys_;
      const qint64 startFrame = static_cast<qint64>(std::llround(area.startFrame));
      const qint64 endFrame = static_cast<qint64>(std::llround(area.endFrame));
      const QString startKey =
          keyframeSelectionKey(area.layerId, area.propertyPath, startFrame);
      const QString endKey =
          keyframeSelectionKey(area.layerId, area.propertyPath, endFrame);
      const bool areaAlreadySelected =
          impl_->selectedMarkerKeys_.contains(startKey) &&
          impl_->selectedMarkerKeys_.contains(endKey);
      if (event->modifiers() & Qt::ControlModifier) {
        auto toggleKey = [&nextSelection](const QString &key) {
          if (nextSelection.contains(key)) {
            nextSelection.remove(key);
          } else {
            nextSelection.insert(key);
          }
        };
        toggleKey(startKey);
        toggleKey(endKey);
      } else if (event->modifiers() & Qt::ShiftModifier) {
        nextSelection.insert(startKey);
        nextSelection.insert(endKey);
      } else {
        nextSelection.clear();
        nextSelection.insert(startKey);
        nextSelection.insert(endKey);
      }
      if (applyMarkerSelectionSet(impl_->keyframeMarkers_, impl_->selectedMarkerKeys_,
                                  nextSelection)) {
        impl_->rebuildMarkerCaches();
        keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
      }
      impl_->dragAreaIndex_ = areaHit.areaIndex;
      impl_->dragAreaPart_ = areaHit.part;
      impl_->dragAreaStartPoint_ = event->position().toPoint();
      impl_->dragAreaOrigStartFrame_ = area.startFrame;
      impl_->dragAreaOrigEndFrame_ = area.endFrame;
      impl_->dragAreaPivotFrame_ =
          (area.startFrame + area.endFrame) * 0.5;
      impl_->dragAreaSelectionIndices_.clear();
      impl_->dragAreaSelectionOrigFrames_.clear();
      if (impl_->proportionalEditingEnabled_) {
        const auto selectedIndices =
            selectedMarkerIndices(impl_->keyframeMarkers_);
        for (const int selectedIndex : selectedIndices) {
          if (selectedIndex < 0 ||
              selectedIndex >= impl_->keyframeMarkers_.size()) {
            continue;
          }
          const auto &selectedMarker =
              impl_->keyframeMarkers_[selectedIndex];
          if (selectedMarker.layerId != area.layerId ||
              selectedMarker.propertyPath != area.propertyPath) {
            continue;
          }
          impl_->dragAreaSelectionIndices_.push_back(selectedIndex);
          impl_->dragAreaSelectionOrigFrames_.push_back(
              selectedMarker.frame);
        }
      }
      if (impl_->dragAreaSelectionIndices_.isEmpty()) {
        impl_->dragAreaSelectionIndices_.push_back(area.startMarkerIndex);
        impl_->dragAreaSelectionIndices_.push_back(area.endMarkerIndex);
        impl_->dragAreaSelectionOrigFrames_.push_back(area.startFrame);
        impl_->dragAreaSelectionOrigFrames_.push_back(area.endFrame);
      }
      impl_->dragAreaSnapLabel_.clear();
      impl_->dragAreaValue_ = area.value;
      setKeyframeContext(area.layerId, area.propertyPath);
      clipSelected(QString(), area.layerId);
      updateHoverToolTip(
          this, event->globalPosition().toPoint(),
          formatKeyframeAreaTooltip(
              area, areaAlreadySelected || impl_->selectedMarkerKeys_.contains(startKey),
              areaHit.part == KeyframeAreaHitPart::Body
                  ? tt("timeline.area_mode_move", "Mode: Move Area")
                  : tt("timeline.area_mode_resize", "Mode: Resize Area")),
          impl_->hoverToolTipText_);
      setCursor(areaHit.part == KeyframeAreaHitPart::Body ? Qt::ClosedHandCursor
                                                          : Qt::SizeHorCursor);
      update();
      event->accept();
      return;
    }
    impl_->draggingMarker_ = false;
    impl_->dragMarkerIndex_ = -1;
    impl_->dragMarkerSelectionIndices_.clear();
    impl_->dragMarkerSelectionOrigFrames_.clear();
    impl_->pendingMarkerSingleClick_ = false;
    impl_->pendingMarkerSingleClickKey_.clear();
    impl_->pendingMarkerSingleClickLabel_.clear();
    impl_->pendingMarkerSingleClickFrame_ = 0.0;
    const DragMode bodyMode = (impl_->activeTool_ == ToolType::Slide)
                                  ? DragMode::SlideBody
                                  : DragMode::MoveBody;
    const auto hit =
        hitTestClips(impl_->clips_, impl_->trackHeights_, impl_->trackTops_,
                     mouseX, mouseY, impl_->pixelsPerFrame_,
                     impl_->horizontalOffset_, impl_->verticalOffset_, bodyMode);
    if (hit.mode != DragMode::None) {
      if (!(event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) &&
          !impl_->selectedMarkerKeys_.isEmpty()) {
        clearKeyframeSelection();
      }
      impl_->dragMode_ = hit.mode;
      impl_->dragClipIndex_ = hit.clipIndex;
      impl_->dragStartX_ = mouseX;
      impl_->dragOrigStartFrame_ = impl_->clips_[hit.clipIndex].startFrame;
      impl_->dragOrigDuration_ = impl_->clips_[hit.clipIndex].durationFrame;
      impl_->dragOrigTrimMinStartFrame_ =
          impl_->clips_[hit.clipIndex].trimMinStartFrame;
      impl_->dragOrigTrimMaxEndFrame_ =
          impl_->clips_[hit.clipIndex].trimMaxEndFrame;
      const auto &clip = impl_->clips_[hit.clipIndex];
      if (clip.kind == TrackClipVisual::Kind::GroupContainer) {
        if (hit.mode != DragMode::MoveBody) {
          impl_->dragMode_ = DragMode::None;
          impl_->dragClipIndex_ = -1;
          updateHoverToolTip(this, event->globalPosition().toPoint(),
                             formatClipTooltip(clip),
                             impl_->hoverToolTipText_);
          event->accept();
          return;
        }
        updateHoverToolTip(this, event->globalPosition().toPoint(),
                           formatClipTooltip(clip), impl_->hoverToolTipText_);
        setCursor(Qt::ClosedHandCursor);
      }
      else if (clip.kind == TrackClipVisual::Kind::Transition) {
        // Select the transition through the existing timeline selection
        // request. Its nil LayerID prevents it from changing layer selection.
        updateHoverToolTip(this, event->globalPosition().toPoint(),
                           formatClipTooltip(clip), impl_->hoverToolTipText_);
        if (!clip.selected) {
          clipSelected(clip.clipId, LayerID::Nil());
        }
        setCursor(hit.mode == DragMode::MoveBody ? Qt::ClosedHandCursor
                                                  : Qt::SizeHorCursor);
      } else {
        clipSelected(clip.clipId, clip.layerId);
        if (hit.mode == DragMode::MoveBody || hit.mode == DragMode::SlideBody)
          setCursor(Qt::ClosedHandCursor);
      }
      event->accept();
      return;
    }
    impl_->pendingBackgroundPress_ = true;
    impl_->backgroundPressPoint_ = event->position().toPoint();
    impl_->backgroundPressModifiers_ = event->modifiers();
    impl_->marqueeAnchorSelectionKeys_ = impl_->selectedMarkerKeys_;
    event->accept();
    return;
  }
  QWidget::mousePressEvent(event);
}

void ArtifactTimelineTrackPainterView::mouseMoveEvent(QMouseEvent *event) {
  const double mouseX = event->position().x();
  const double mouseY = event->position().y();

  if (impl_->audioFadeDragClipIndex_ >= 0 &&
      impl_->audioFadeDragClipIndex_ < impl_->clips_.size() &&
      (event->buttons() & Qt::LeftButton)) {
    const QPoint currentPos = event->position().toPoint();
    const int dragDistance =
        (currentPos - impl_->audioFadeDragStartPoint_).manhattanLength();
    if (!impl_->audioFadeDragging_ &&
        dragDistance >= QApplication::startDragDistance()) {
      impl_->audioFadeDragging_ = true;
    }
    if (impl_->audioFadeDragging_) {
      auto &clip = impl_->clips_[impl_->audioFadeDragClipIndex_];
      const double clipWidth = std::max(2.0, clip.durationFrame *
                                               impl_->pixelsPerFrame_);
      const double innerWidth = std::max(1.0, clipWidth - 8.0);
      const double clipLeft = clip.startFrame * impl_->pixelsPerFrame_ -
                              impl_->horizontalOffset_ + 4.0;
      const double clipRight = clipLeft + innerWidth;
      const double normalized = impl_->audioFadeDragIn_
          ? (mouseX - clipLeft) / innerWidth
          : (clipRight - mouseX) / innerWidth;
      const double fadeFrames = std::clamp(normalized, 0.0, 1.0) *
                                std::max(0.0, clip.durationFrame);
      if (impl_->audioFadeDragIn_) {
        clip.audioFadeInFrames = fadeFrames;
      } else {
        clip.audioFadeOutFrames = fadeFrames;
      }
      touchTimelineVisuals();
      update();
    }
    event->accept();
    return;
  }

  if (impl_->scrubDragging_ && (event->buttons() & Qt::LeftButton)) {
    const double ppf = std::max(0.001, impl_->pixelsPerFrame_);
    const double frame = (mouseX + impl_->horizontalOffset_) / ppf;
    const double clamped = std::clamp(
        frame, 0.0, std::max(0.0, impl_->durationFrames_ - 1.0));
    const double evaluatedFrame = std::round(clamped);
    if (std::abs(evaluatedFrame - impl_->scrubLastFrame_) >= 0.5) {
      impl_->scrubLastFrame_ = evaluatedFrame;
      setCurrentFrame(evaluatedFrame);
      // Use the same authoritative seek path as the ruler/playhead overlay.
      // Publishing FrameChanged directly used to redraw subscribers without
      // first advancing the composition and duplicated work at sub-frame rate.
      ArtifactCore::globalEventBus().publish<TimelineSeekRequestedEvent>(
          TimelineSeekRequestedEvent{evaluatedFrame});
    }
    event->accept();
    return;
  }

  if (impl_->draggingCompositionMarker_ &&
      impl_->dragCompositionMarkerIndex_ >= 0 &&
      impl_->dragCompositionMarkerIndex_ < impl_->compositionMarkers_.size() &&
      (event->buttons() & Qt::LeftButton)) {
    const double ppf = std::max(0.001, impl_->pixelsPerFrame_);
    const double frame = (mouseX + impl_->horizontalOffset_) / ppf;
    const double clamped = std::clamp(
        frame, 0.0, std::max(0.0, impl_->durationFrames_ - 1.0));
    impl_->compositionMarkers_[impl_->dragCompositionMarkerIndex_].frame =
        std::round(clamped);
    touchTimelineVisuals();
    update();
    event->accept();
    return;
  }

  if (impl_->draggingLayerMarker_ &&
      impl_->dragLayerMarkerIndex_ >= 0 &&
      impl_->dragLayerMarkerIndex_ < impl_->layerMarkers_.size() &&
      (event->buttons() & Qt::LeftButton)) {
    const double ppf = std::max(0.001, impl_->pixelsPerFrame_);
    const double frame = (mouseX + impl_->horizontalOffset_) / ppf;
    const double clamped = std::clamp(
        frame, 0.0, std::max(0.0, impl_->durationFrames_ - 1.0));
    impl_->layerMarkers_[impl_->dragLayerMarkerIndex_].frame =
        std::round(clamped);
    touchTimelineVisuals();
    update();
    event->accept();
    return;
  }

  const double ppf = impl_->pixelsPerFrame_;
  const bool clipDragActive =
      impl_->dragMode_ != DragMode::None && impl_->dragClipIndex_ >= 0;
  // Clip dragging does not consume keyframe hit geometry. Avoid rebuilding the
  // area list and scanning every marker for each high-frequency mouse event.
  // 非 drag 時は paint と共有の validated cache を使い、marker 走査を繰返さない
  // (QVector の暗黙共有のためコピーは軽量。hitTest は mouse 依存で毎回実行)。
  const QVector<KeyframeAreaVisual> keyframeAreas =
      clipDragActive ? QVector<KeyframeAreaVisual>{} : impl_->ensureKeyframeAreaCache();
  const MarkerHitResult markerHit = clipDragActive
      ? MarkerHitResult{}
      : hitTestMarkers(
            impl_->keyframeMarkers_, impl_->trackHeights_, impl_->trackTops_,
            mouseX, mouseY, ppf, impl_->horizontalOffset_,
            impl_->verticalOffset_);
  const auto areaHit = hitTestKeyframeAreas(keyframeAreas, mouseX, mouseY);

  if ((event->buttons() & Qt::LeftButton) && impl_->pendingBackgroundPress_ &&
      impl_->dragMode_ == DragMode::None && impl_->dragMarkerIndex_ < 0) {
    const QPoint currentPos = event->position().toPoint();
    const int dragDistance =
        (currentPos - impl_->backgroundPressPoint_).manhattanLength();
    if (!impl_->marqueeSelecting_ &&
        dragDistance >= QApplication::startDragDistance()) {
      impl_->marqueeSelecting_ = true;
      setCursor(Qt::CrossCursor);
      updateHoverToolTip(this, event->globalPosition().toPoint(), QString(),
                         impl_->hoverToolTipText_);
    }
    if (impl_->marqueeSelecting_) {
      impl_->marqueeSelectionRect_ =
          normalizedSelectionRect(impl_->backgroundPressPoint_, currentPos);
      QSet<QString> nextSelection = markerKeysInSelectionRect(
          impl_->keyframeMarkers_, impl_->trackHeights_, impl_->trackTops_,
          impl_->pixelsPerFrame_, impl_->horizontalOffset_,
          impl_->verticalOffset_, impl_->marqueeSelectionRect_);
      if (impl_->backgroundPressModifiers_ & Qt::ControlModifier) {
        QSet<QString> toggled = impl_->marqueeAnchorSelectionKeys_;
        for (const auto &key : nextSelection) {
          if (toggled.contains(key)) {
            toggled.remove(key);
          } else {
            toggled.insert(key);
          }
        }
        nextSelection = std::move(toggled);
      } else if (impl_->backgroundPressModifiers_ & Qt::ShiftModifier) {
        nextSelection.unite(impl_->marqueeAnchorSelectionKeys_);
      }
      if (applyMarkerSelectionSet(impl_->keyframeMarkers_,
                                  impl_->selectedMarkerKeys_, nextSelection)) {
        impl_->rebuildMarkerCaches();
        keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
      }
      update();
      event->accept();
      return;
    }
  }

  if ((event->buttons() & Qt::LeftButton) && impl_->dragHandleMarkerIndex_ >= 0) {
    const QPoint currentPos = event->position().toPoint();
    const int dragDistance =
        (currentPos - impl_->dragMarkerStartPoint_).manhattanLength();
    if (!impl_->draggingHandle_ &&
        dragDistance >= QApplication::startDragDistance()) {
      impl_->draggingHandle_ = true;
      setCursor(Qt::CrossCursor);
    }
    if (impl_->draggingHandle_ &&
        impl_->dragHandleMarkerIndex_ >= 0 &&
        impl_->dragHandleMarkerIndex_ < impl_->keyframeMarkers_.size()) {
      auto &marker = impl_->keyframeMarkers_[impl_->dragHandleMarkerIndex_];
      const double ppf = impl_->pixelsPerFrame_;
      const double deltaFramePx = mouseX - impl_->dragMarkerStartPoint_.x();
      const double deltaValuePx = mouseY - impl_->dragMarkerStartPoint_.y();
      const double newFrameOffset = impl_->dragHandleOrigFrameOffset_ + deltaFramePx / ppf;
      const double valueToPixelScale = std::max(2.0, static_cast<double>(
          impl_->trackHeights_.isEmpty() ? kDefaultTrackHeight
          : impl_->trackHeights_[marker.trackIndex])) * 0.25;
      const double newValueOffset = impl_->dragHandleOrigValueOffset_ - deltaValuePx / valueToPixelScale;
      if (impl_->dragHandleIncoming_) {
        marker.inHandleFrameOffset = newFrameOffset;
        marker.inHandleValueOffset = newValueOffset;
      } else {
        marker.outHandleFrameOffset = newFrameOffset;
        marker.outHandleValueOffset = newValueOffset;
      }
      update();
    }
    event->accept();
    return;
  }

  if ((event->buttons() & Qt::LeftButton) && impl_->dragMarkerIndex_ >= 0) {
    const QPoint currentPos = event->position().toPoint();
    const int dragDistance =
        (currentPos - impl_->dragMarkerStartPoint_).manhattanLength();
    if (!impl_->draggingMarker_ &&
        dragDistance >= QApplication::startDragDistance()) {
      impl_->draggingMarker_ = true;
      impl_->pendingMarkerSingleClick_ = false;
      impl_->pendingMarkerSingleClickKey_.clear();
      impl_->pendingMarkerSingleClickLabel_.clear();
      impl_->pendingMarkerSingleClickFrame_ = 0.0;
      setCursor(Qt::ClosedHandCursor);
    }
    if (impl_->draggingMarker_) {
      // 水平ドラッグ成分 = 時間移動
      const double rawDeltaFrames =
          (event->position().x() - impl_->dragMarkerStartPoint_.x()) / 
          std::max<double>(0.001, static_cast<double>(impl_->pixelsPerFrame_));
      // 垂直ドラッグ成分 = 値変更（ピクセル → 値変換係数: トラック高さ = 概算値幅）
      const double rawDeltaYPixels =
          event->position().y() - impl_->dragMarkerStartPoint_.y();
      // 修飾キーによる軸ロック: Shift=時間のみ（値固定）, Ctrl=値のみ（時間固定）
      const bool timeOnlyDrag = (event->modifiers() & Qt::ShiftModifier) != 0;
      const bool valueOnlyDrag = (event->modifiers() & Qt::ControlModifier) != 0;
      const bool freeMoveDrag = !timeOnlyDrag && !valueOnlyDrag;
      const bool applyTimeChange = !valueOnlyDrag;
      const bool applyValueChange = !timeOnlyDrag && (freeMoveDrag || valueOnlyDrag);
      const auto &dragMarker = impl_->keyframeMarkers_[impl_->dragMarkerIndex_];
      const int markerTrackHeight =
          (dragMarker.trackIndex >= 0 &&
           dragMarker.trackIndex < impl_->trackHeights_.size())
              ? impl_->trackHeights_[dragMarker.trackIndex]
              : kDefaultTrackHeight;
      const QString dragPropertyPath = dragMarker.propertyPath.trimmed();
      double valueScalePerPixel = 0.0;
      if (freeMoveDrag || valueOnlyDrag) {
        if (dragPropertyPath == QStringLiteral("audio.volume") ||
            dragPropertyPath == QStringLiteral("audio.pan")) {
          valueScalePerPixel = 2.0 /
              std::max(4.0, static_cast<double>(markerTrackHeight - 12));
        } else if (dragPropertyPath == QStringLiteral("audio.clipGainDb")) {
          valueScalePerPixel = 72.0 /
              std::max(4.0, static_cast<double>(markerTrackHeight - 12));
        } else {
          valueScalePerPixel = 1.0 /
              std::max(4.0, static_cast<double>(markerTrackHeight));
        }
      }
      const double rawDeltaValue = rawDeltaYPixels * valueScalePerPixel *
          ((dragPropertyPath == QStringLiteral("audio.volume") ||
            dragPropertyPath == QStringLiteral("audio.pan") ||
            dragPropertyPath == QStringLiteral("audio.clipGainDb"))
               ? -1.0 : 1.0);
      QString snapLabel;
      double targetFrame = impl_->dragMarkerOrigFrame_;
      if (applyTimeChange) {
        targetFrame = std::clamp(
            snappedKeyframeDragTargetFrame(
                impl_->dragMarkerOrigFrame_, rawDeltaFrames, impl_->currentFrame_,
                event->modifiers(), &snapLabel),
            0.0, std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)));
      } else {
        targetFrame = impl_->dragMarkerOrigFrame_;
      }
      const double deltaFrames = targetFrame - impl_->dragMarkerOrigFrame_;
      const double deltaValue = applyValueChange ? rawDeltaValue : 0.0;
      if (applyValueChange && std::abs(deltaValue) > 0.0001) {
        if (snapLabel.isEmpty()) {
          snapLabel = QStringLiteral("Val %1").arg(
              QString::number(deltaValue, 'f', 3));
        } else {
          snapLabel += QStringLiteral(", Val %1").arg(
              QString::number(deltaValue, 'f', 3));
        }
      }
      if (!impl_->proportionalEditingEnabled_ ||
          impl_->dragMarkerSelectionIndices_.size() <= 1) {
        const int dragCollisionCount = keyframeDragCollisionCount(
            impl_->keyframeMarkers_, impl_->dragMarkerSelectionIndices_,
            impl_->dragMarkerSelectionOrigFrames_, deltaFrames,
            std::max<double>(0.0,
                             static_cast<double>(impl_->durationFrames_ - 1.0)));
        if (dragCollisionCount > 0) {
          if (snapLabel.isEmpty()) {
            snapLabel = formatKeyframeCollisionLabel(dragCollisionCount);
          } else {
            snapLabel += QStringLiteral(", %1")
                             .arg(formatKeyframeCollisionLabel(dragCollisionCount));
          }
        }
      }
      const qint64 roundedTargetFrame =
          static_cast<qint64>(std::llround(targetFrame));
      if (roundedTargetFrame == impl_->dragMarkerLastPaintFrame_ &&
          snapLabel == impl_->dragMarkerSnapLabel_) {
        event->accept();
        return;
      }
      impl_->dragMarkerTargetFrame_ = targetFrame;
      impl_->dragMarkerLastPaintFrame_ = roundedTargetFrame;
      impl_->dragMarkerSnapLabel_ = snapLabel;
      updateHoverToolTip(
          this, event->globalPosition().toPoint(),
          formatKeyframeDragTooltip(static_cast<int>(impl_->dragMarkerSelectionIndices_.size()),
                                    deltaFrames, targetFrame, snapLabel,
                                    impl_->proportionalEditingEnabled_,
                                    impl_->proportionalEditRadius_),
          impl_->hoverToolTipText_);
      QRectF dirtyRect;
      bool hasDirty = false;
      const int selectionCount =
          static_cast<int>(impl_->dragMarkerSelectionIndices_.size());
      for (int i = 0; i < impl_->dragMarkerSelectionIndices_.size(); ++i) {
        const int selectedIndex = impl_->dragMarkerSelectionIndices_[i];
        if (selectedIndex < 0 || selectedIndex >= impl_->keyframeMarkers_.size() ||
            i >= impl_->dragMarkerSelectionOrigFrames_.size()) {
          continue;
        }
        const auto originalMarker = impl_->keyframeMarkers_[selectedIndex];
        const double originalFrame = impl_->dragMarkerSelectionOrigFrames_[i];
        const double markerDeltaFrames = proportionalTimelineDelta(
            originalFrame, impl_->dragMarkerOrigFrame_, deltaFrames,
            impl_->proportionalEditingEnabled_, impl_->proportionalEditRadius_,
            selectionCount);
        const double newFrame = std::clamp(
            originalFrame + markerDeltaFrames, 0.0,
            std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)));
        auto &mutableMarker = impl_->keyframeMarkers_[selectedIndex];
        mutableMarker.frame = newFrame;
        if (applyValueChange && i < impl_->dragMarkerSelectionOrigValues_.size()) {
          const QVariant &originalValue = impl_->dragMarkerSelectionOrigValues_[i];
          QVariant nextValue;
          bool valueChanged = false;
          const std::optional<ArtifactCore::PropertyType> originalType =
              i < impl_->dragMarkerSelectionOrigTypes_.size()
                  ? impl_->dragMarkerSelectionOrigTypes_[i]
                  : std::nullopt;
          if (originalType && *originalType == ArtifactCore::PropertyType::Integer) {
            bool doubleOk = false;
            const double numericValue = originalValue.toDouble(&doubleOk);
            if (doubleOk) {
              nextValue = QVariant(static_cast<qint64>(
                  std::llround(numericValue + deltaValue)));
              valueChanged = (nextValue != originalValue);
            }
          } else if (originalType && *originalType == ArtifactCore::PropertyType::Float) {
            bool doubleOk = false;
            const double numericValue = originalValue.toDouble(&doubleOk);
            if (doubleOk) {
              nextValue = QVariant(numericValue + deltaValue);
              valueChanged = (nextValue != originalValue);
            }
          } else if (originalValue.canConvert<double>()) {
            nextValue = QVariant(originalValue.toDouble() + deltaValue);
            valueChanged = (nextValue != originalValue);
          }
          if (valueChanged) {
            mutableMarker.value = nextValue;
            impl_->dragMarkerValueChanged_ = true;
          }
        }
        const QRectF originalRect = markerHitRectFor(
            originalMarker, impl_->trackHeights_, impl_->trackTops_,
            impl_->pixelsPerFrame_, impl_->horizontalOffset_,
            impl_->verticalOffset_);
        const QRectF updatedRect = markerHitRectFor(
            mutableMarker, impl_->trackHeights_, impl_->trackTops_,
            impl_->pixelsPerFrame_, impl_->horizontalOffset_,
            impl_->verticalOffset_);
        if (originalRect.isValid()) {
          dirtyRect = hasDirty ? dirtyRect.united(originalRect) : originalRect;
          hasDirty = true;
        }
        if (updatedRect.isValid()) {
          dirtyRect = hasDirty ? dirtyRect.united(updatedRect) : updatedRect;
          hasDirty = true;
        }
      }
      if (!dirtyRect.isValid()) {
        const double newFrame = std::clamp(
            impl_->dragMarkerOrigFrame_ + deltaFrames, 0.0,
            std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)));
        const qreal oldX = impl_->dragMarkerOrigFrame_ * impl_->pixelsPerFrame_ -
                           impl_->horizontalOffset_;
        const qreal newX =
            newFrame * impl_->pixelsPerFrame_ - impl_->horizontalOffset_;
        dirtyRect = QRectF(QPointF(std::min(oldX, newX) - 12.0, 0.0),
                           QPointF(std::max(oldX, newX) + 12.0, height()));
      }
      update(dirtyRect.adjusted(-6.0, -6.0, 6.0, 6.0).toAlignedRect());
      event->accept();
      return;
    }
  }

  if ((event->buttons() & Qt::LeftButton) && impl_->dragAreaIndex_ >= 0 &&
      impl_->dragAreaIndex_ < keyframeAreas.size() &&
      impl_->dragAreaSelectionIndices_.size() >= 2) {
    const auto &area = keyframeAreas[impl_->dragAreaIndex_];
    const double maxFrame =
        std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0));
    const double rawDeltaFrames =
        (event->position().x() - impl_->dragAreaStartPoint_.x()) /
        std::max<double>(0.001, static_cast<double>(impl_->pixelsPerFrame_));
    double targetStartFrame = impl_->dragAreaOrigStartFrame_;
    double targetEndFrame = impl_->dragAreaOrigEndFrame_;
    if (impl_->dragAreaPart_ == KeyframeAreaHitPart::Body) {
      const double deltaFrames = keyframeAreaBodyTargetDelta(
          impl_->keyframeMarkers_, area, rawDeltaFrames, maxFrame);
      targetStartFrame = impl_->dragAreaOrigStartFrame_ + deltaFrames;
      targetEndFrame = impl_->dragAreaOrigEndFrame_ + deltaFrames;
    } else if (impl_->dragAreaPart_ == KeyframeAreaHitPart::LeftEdge) {
      targetStartFrame = keyframeAreaEdgeTargetFrame(
          impl_->keyframeMarkers_, area, impl_->dragAreaPart_,
          impl_->dragAreaOrigStartFrame_ + rawDeltaFrames, maxFrame);
    } else if (impl_->dragAreaPart_ == KeyframeAreaHitPart::RightEdge) {
      targetEndFrame = keyframeAreaEdgeTargetFrame(
          impl_->keyframeMarkers_, area, impl_->dragAreaPart_,
          impl_->dragAreaOrigEndFrame_ + rawDeltaFrames, maxFrame);
    }

    const qint64 roundedStartFrame =
        static_cast<qint64>(std::llround(targetStartFrame));
    const qint64 roundedEndFrame =
        static_cast<qint64>(std::llround(targetEndFrame));
    const QString snapLabel =
        QStringLiteral("F%1 - F%2").arg(roundedStartFrame).arg(roundedEndFrame);
    if (snapLabel == impl_->dragAreaSnapLabel_) {
      event->accept();
      return;
    }

    impl_->dragAreaSnapLabel_ = snapLabel;
    const bool proportionalAreaEdit =
        impl_->proportionalEditingEnabled_ &&
        impl_->dragAreaSelectionIndices_.size() > 2;
    const QString areaModeText =
        proportionalAreaEdit
            ? tt("timeline.area_drag_preview_proportional",
                 "Preview: F%1 -> F%2 / Proportional %3f")
                  .arg(roundedStartFrame)
                  .arg(roundedEndFrame)
                  .arg(QString::number(impl_->proportionalEditRadius_, 'f', 1))
            : tt("timeline.area_drag_preview", "Preview: F%1 -> F%2")
                  .arg(roundedStartFrame)
                  .arg(roundedEndFrame);
    updateHoverToolTip(
        this, event->globalPosition().toPoint(),
        formatKeyframeAreaTooltip(
            area, true, areaModeText),
        impl_->hoverToolTipText_);

    QRectF dirtyRect;
    bool hasDirty = false;
    const int selectionCount =
        static_cast<int>(impl_->dragAreaSelectionIndices_.size());
    for (int i = 0; i < impl_->dragAreaSelectionIndices_.size(); ++i) {
      const int selectedIndex = impl_->dragAreaSelectionIndices_[i];
      if (selectedIndex < 0 || selectedIndex >= impl_->keyframeMarkers_.size() ||
          i >= impl_->dragAreaSelectionOrigFrames_.size()) {
        continue;
      }
      const auto originalMarker = impl_->keyframeMarkers_[selectedIndex];
      auto &mutableMarker = impl_->keyframeMarkers_[selectedIndex];
      if (impl_->dragAreaPart_ == KeyframeAreaHitPart::Body &&
          proportionalAreaEdit) {
        const double originalFrame = impl_->dragAreaSelectionOrigFrames_[i];
        const double markerDeltaFrames = proportionalTimelineDelta(
            originalFrame, impl_->dragAreaPivotFrame_,
            targetStartFrame - impl_->dragAreaOrigStartFrame_,
            true, impl_->proportionalEditRadius_, selectionCount);
        mutableMarker.frame = std::clamp(
            originalFrame + markerDeltaFrames, 0.0, maxFrame);
      } else if (impl_->dragAreaPart_ == KeyframeAreaHitPart::LeftEdge &&
                 proportionalAreaEdit) {
        const double originalFrame = impl_->dragAreaSelectionOrigFrames_[i];
        mutableMarker.frame = std::clamp(
            proportionalTimelineScaledFrame(
                originalFrame,
                impl_->dragAreaOrigStartFrame_,
                impl_->dragAreaOrigEndFrame_,
                targetStartFrame,
                true,
                impl_->proportionalEditRadius_,
                selectionCount),
            0.0, maxFrame);
      } else if (impl_->dragAreaPart_ == KeyframeAreaHitPart::RightEdge &&
                 proportionalAreaEdit) {
        const double originalFrame = impl_->dragAreaSelectionOrigFrames_[i];
        mutableMarker.frame = std::clamp(
            proportionalTimelineScaledFrame(
                originalFrame,
                impl_->dragAreaOrigEndFrame_,
                impl_->dragAreaOrigStartFrame_,
                targetEndFrame,
                true,
                impl_->proportionalEditRadius_,
                selectionCount),
            0.0, maxFrame);
      } else {
        mutableMarker.frame = (i == 0) ? targetStartFrame : targetEndFrame;
      }
      const QRectF originalRect = markerHitRectFor(
          originalMarker, impl_->trackHeights_, impl_->trackTops_,
          impl_->pixelsPerFrame_, impl_->horizontalOffset_, impl_->verticalOffset_);
      const QRectF updatedRect = markerHitRectFor(
          mutableMarker, impl_->trackHeights_, impl_->trackTops_,
          impl_->pixelsPerFrame_, impl_->horizontalOffset_, impl_->verticalOffset_);
      if (originalRect.isValid()) {
        dirtyRect = hasDirty ? dirtyRect.united(originalRect) : originalRect;
        hasDirty = true;
      }
      if (updatedRect.isValid()) {
        dirtyRect = hasDirty ? dirtyRect.united(updatedRect) : updatedRect;
        hasDirty = true;
      }
    }
    if (area.bodyRect.isValid()) {
      dirtyRect = hasDirty ? dirtyRect.united(area.bodyRect) : area.bodyRect;
      hasDirty = true;
    }
    if (hasDirty) {
      update(dirtyRect.adjusted(-8.0, -8.0, 8.0, 8.0).toAlignedRect());
    } else {
      update();
    }
    event->accept();
    return;
  }

  if (impl_->dragMode_ != DragMode::None && impl_->dragClipIndex_ >= 0) {
    const auto oldClip = impl_->clips_[impl_->dragClipIndex_];
    const double deltaFrames =
        (mouseX - impl_->dragStartX_) / std::max(0.001, ppf);
    auto &clip = impl_->clips_[impl_->dragClipIndex_];
    QString clipSnapLabel;
    switch (impl_->dragMode_) {
    case DragMode::MoveBody: {
      clip.startFrame = snapTimelineFrameToEditTargets(
          impl_->dragOrigStartFrame_ + deltaFrames, impl_->clips_,
          impl_->keyframeMarkers_, impl_->currentFrame_, ppf, event->modifiers(),
          &clipSnapLabel, impl_->dragClipIndex_);
      if (clip.hasTrimSourceRange) {
        const double rangeDelta = clip.startFrame - impl_->dragOrigStartFrame_;
        clip.trimMinStartFrame = impl_->dragOrigTrimMinStartFrame_ + rangeDelta;
        clip.trimMaxEndFrame = impl_->dragOrigTrimMaxEndFrame_ + rangeDelta;
      }
      break;
    }
    case DragMode::ResizeLeft: {
      const double end = impl_->dragOrigStartFrame_ + impl_->dragOrigDuration_;
      const double minStart = clip.hasTrimSourceRange
                                  ? impl_->dragOrigTrimMinStartFrame_
                                  : 0.0;
      const double snappedStart = snapTimelineFrameToEditTargets(
          impl_->dragOrigStartFrame_ + deltaFrames, impl_->clips_,
          impl_->keyframeMarkers_, impl_->currentFrame_, ppf, event->modifiers(),
          &clipSnapLabel, impl_->dragClipIndex_);
      clip.startFrame = std::clamp(snappedStart, minStart, end - 1.0);
      clip.durationFrame = end - clip.startFrame;
      break;
    }
    case DragMode::ResizeRight: {
      const double maxEnd = clip.hasTrimSourceRange
                                ? impl_->dragOrigTrimMaxEndFrame_
                                : std::numeric_limits<double>::max();
      const double snappedEnd = snapTimelineFrameToEditTargets(
          impl_->dragOrigStartFrame_ + impl_->dragOrigDuration_ + deltaFrames,
          impl_->clips_, impl_->keyframeMarkers_, impl_->currentFrame_,
          ppf, event->modifiers(), &clipSnapLabel, impl_->dragClipIndex_);
      const double newEnd = std::clamp(snappedEnd, clip.startFrame + 1.0, maxEnd);
      clip.durationFrame = std::max(1.0, newEnd - clip.startFrame);
      break;
    }
    case DragMode::SlideBody: {
      const double snappedStart = snapTimelineFrameToEditTargets(
          impl_->dragOrigStartFrame_ + deltaFrames, impl_->clips_,
          impl_->keyframeMarkers_, impl_->currentFrame_, ppf, event->modifiers(),
          &clipSnapLabel, impl_->dragClipIndex_);
      double minBound = 0.0;
      double maxBound = std::numeric_limits<double>::max();
      if (clip.hasTrimSourceRange) {
        minBound = impl_->dragOrigTrimMinStartFrame_;
        maxBound = impl_->dragOrigTrimMaxEndFrame_ - impl_->dragOrigDuration_;
      }
      clip.startFrame = std::clamp(snappedStart, minBound, maxBound);
      clip.durationFrame = impl_->dragOrigDuration_;
      break;
    }
    default:
      break;
    }

    const QRectF dirtyRect =
        clipRectFor(oldClip, impl_->trackHeights_, impl_->trackTops_, ppf,
                    impl_->horizontalOffset_, impl_->verticalOffset_)
            .united(sourceClipRectFor(oldClip, impl_->trackHeights_,
                                      impl_->trackTops_, ppf,
                                      impl_->horizontalOffset_,
                                      impl_->verticalOffset_))
            .united(clipRectFor(clip, impl_->trackHeights_, impl_->trackTops_, ppf,
                                impl_->horizontalOffset_,
                                impl_->verticalOffset_))
            .united(sourceClipRectFor(clip, impl_->trackHeights_,
                                      impl_->trackTops_, ppf,
                                      impl_->horizontalOffset_,
                                      impl_->verticalOffset_));
    update(dirtyRect.adjusted(-2.0, -2.0, 2.0, 2.0).toAlignedRect());
    event->accept();
    return;
  }

  const DragMode hoverBodyMode = (impl_->activeTool_ == ToolType::Slide)
                                     ? DragMode::SlideBody
                                     : DragMode::MoveBody;
  const auto hit =
      hitTestClips(impl_->clips_, impl_->trackHeights_, impl_->trackTops_,
                   mouseX, mouseY, ppf, impl_->horizontalOffset_,
                   impl_->verticalOffset_, hoverBodyMode);
  const bool clipHoverChanged = (hit.clipIndex != impl_->hoverClipIndex_ ||
                                 hit.mode != impl_->hoverEdge_);
  const auto oldHoverClipIndex = impl_->hoverClipIndex_;
  const auto isTransitionClipAt = [this](const int index) {
    return index >= 0 && index < impl_->clips_.size() &&
           impl_->clips_[index].kind == TrackClipVisual::Kind::Transition;
  };
  const bool transitionHoverChanged =
      (isTransitionClipAt(oldHoverClipIndex) ||
       (hit.clipIndex >= 0 && hit.clipIndex < impl_->clips_.size() &&
        impl_->clips_[hit.clipIndex].kind == TrackClipVisual::Kind::Transition)) &&
      oldHoverClipIndex != hit.clipIndex;
  const auto oldHoverEdge = impl_->hoverEdge_;
  const int oldHoverMarkerIndex = impl_->hoverMarkerIndex_;
  const int oldHoverAreaIndex = impl_->hoverAreaIndex_;
  const QPoint oldReadoutPosition = impl_->hoverReadoutPosition_;
  const bool oldReadoutVisible = impl_->hoverReadoutVisible_;
  impl_->hoverClipIndex_ = hit.clipIndex;
  impl_->hoverEdge_ = hit.mode;
  impl_->hoverMarkerIndex_ = markerHit.markerIndex;
  impl_->hoverAreaIndex_ = areaHit.areaIndex;
  impl_->hoverReadoutVisible_ =
      !impl_->panning_ && hit.clipIndex < 0 && markerHit.markerIndex < 0 &&
      areaHit.areaIndex < 0;
  if (impl_->hoverReadoutVisible_) {
    impl_->hoverReadoutPosition_ = event->position().toPoint();
    const qint64 hoverFrame = static_cast<qint64>(std::llround(
        std::max(0.0, (mouseX + impl_->horizontalOffset_) / ppf)));
    if (hoverFrame != impl_->hoverReadoutFrame_) {
      impl_->hoverReadoutFrame_ = hoverFrame;
      // Frame + timecode readout (fractional rates are rounded for display).
      double fps = 30.0;
      if (auto *svc = ArtifactProjectService::instance()) {
        if (auto comp = svc->currentComposition().lock()) {
          fps = safeTimelineFrameRate(comp);
        }
      }
      const qint64 framesPerSecond = std::max<qint64>(1, std::llround(fps));
      const qint64 withinSecond = hoverFrame % framesPerSecond;
      const qint64 totalSeconds = hoverFrame / framesPerSecond;
      impl_->hoverReadoutText_ =
          QStringLiteral("F %1  %2:%3:%4:%5")
              .arg(hoverFrame)
              .arg(totalSeconds / 3600, 2, 10, QLatin1Char('0'))
              .arg((totalSeconds / 60) % 60, 2, 10, QLatin1Char('0'))
              .arg(totalSeconds % 60, 2, 10, QLatin1Char('0'))
              .arg(withinSecond, 2, 10, QLatin1Char('0'));
    }
  }

  if (impl_->hoverMarkerIndex_ >= 0) {
    setCursor(Qt::PointingHandCursor);
  } else if (impl_->hoverAreaIndex_ >= 0) {
    setCursor(areaHit.part == KeyframeAreaHitPart::Body ? Qt::OpenHandCursor
                                                        : Qt::SizeHorCursor);
  } else {
    switch (hit.mode) {
    case DragMode::ResizeLeft:
    case DragMode::ResizeRight:
      setCursor(Qt::SizeHorCursor);
      break;
    case DragMode::MoveBody:
    case DragMode::SlideBody:
      setCursor(Qt::OpenHandCursor);
      break;
    default:
      setCursor(Qt::ArrowCursor);
      break;
    }
  }

  if (!impl_->panning_) {
    QString tooltipText;
    const int nearestMarkerIndex =
        impl_->nearestMarkerIndexForFrame(impl_->currentFrame_);
    if (impl_->hoverMarkerIndex_ >= 0 &&
        impl_->hoverMarkerIndex_ < impl_->keyframeMarkers_.size()) {
      tooltipText = formatMarkerTooltip(
          impl_->keyframeMarkers_[impl_->hoverMarkerIndex_], impl_->currentFrame_,
          true, impl_->hoverMarkerIndex_ == nearestMarkerIndex);
    } else if (impl_->hoverAreaIndex_ >= 0 &&
               impl_->hoverAreaIndex_ < keyframeAreas.size()) {
      const auto &hoveredArea = keyframeAreas[impl_->hoverAreaIndex_];
      tooltipText = formatKeyframeAreaTooltip(
          hoveredArea,
          hoveredArea.startMarkerIndex >= 0 &&
              hoveredArea.startMarkerIndex < impl_->keyframeMarkers_.size() &&
              impl_->keyframeMarkers_[hoveredArea.startMarkerIndex].selected,
          areaHit.part == KeyframeAreaHitPart::Body
              ? tt("timeline.area_mode_move", "Mode: Move Area")
              : tt("timeline.area_mode_resize", "Mode: Resize Area"));
    } else if (impl_->hoverClipIndex_ >= 0 &&
               impl_->hoverClipIndex_ < impl_->clips_.size()) {
      tooltipText = formatClipTooltip(impl_->clips_[impl_->hoverClipIndex_]);
    }
    tooltipText = appendRamPreviewPriorityHint(tooltipText);
    updateHoverToolTip(this, event->globalPosition().toPoint(), tooltipText,
                       impl_->hoverToolTipText_);
  }

  QRectF dirtyRect;
  bool hasDirty = false;
  if (clipHoverChanged) {
    if (oldHoverClipIndex >= 0 && oldHoverClipIndex < impl_->clips_.size()) {
      dirtyRect =
          clipRectFor(impl_->clips_[oldHoverClipIndex], impl_->trackHeights_,
                      impl_->trackTops_, ppf, impl_->horizontalOffset_,
                      impl_->verticalOffset_);
      hasDirty = true;
    }
    if (hit.clipIndex >= 0 && hit.clipIndex < impl_->clips_.size()) {
      const QRectF rect =
          clipRectFor(impl_->clips_[hit.clipIndex], impl_->trackHeights_,
                      impl_->trackTops_, ppf, impl_->horizontalOffset_,
                      impl_->verticalOffset_);
      dirtyRect = hasDirty ? dirtyRect.united(rect) : rect;
      hasDirty = true;
    }
    if (!dirtyRect.isValid() && oldHoverEdge != hit.mode) {
      dirtyRect = QRectF(0.0, 0.0, width(), height());
      hasDirty = true;
    }
  }
  if (oldHoverMarkerIndex != impl_->hoverMarkerIndex_) {
    if (oldHoverMarkerIndex >= 0 &&
        oldHoverMarkerIndex < impl_->keyframeMarkers_.size()) {
      const QRectF rect = markerHitRectFor(
          impl_->keyframeMarkers_[oldHoverMarkerIndex], impl_->trackHeights_,
          impl_->trackTops_, ppf, impl_->horizontalOffset_,
          impl_->verticalOffset_);
      dirtyRect = hasDirty ? dirtyRect.united(rect) : rect;
      hasDirty = true;
    }
    if (impl_->hoverMarkerIndex_ >= 0 &&
        impl_->hoverMarkerIndex_ < impl_->keyframeMarkers_.size()) {
      const QRectF rect =
          markerHitRectFor(impl_->keyframeMarkers_[impl_->hoverMarkerIndex_],
                           impl_->trackHeights_, impl_->trackTops_, ppf,
                           impl_->horizontalOffset_, impl_->verticalOffset_);
      dirtyRect = hasDirty ? dirtyRect.united(rect) : rect;
      hasDirty = true;
    }
  }
  if (oldHoverAreaIndex != impl_->hoverAreaIndex_) {
    if (oldHoverAreaIndex >= 0 && oldHoverAreaIndex < keyframeAreas.size()) {
      dirtyRect = hasDirty ? dirtyRect.united(keyframeAreas[oldHoverAreaIndex].bodyRect)
                           : keyframeAreas[oldHoverAreaIndex].bodyRect;
      hasDirty = true;
    }
    if (impl_->hoverAreaIndex_ >= 0 &&
        impl_->hoverAreaIndex_ < keyframeAreas.size()) {
      dirtyRect = hasDirty ? dirtyRect.united(keyframeAreas[impl_->hoverAreaIndex_].bodyRect)
                           : keyframeAreas[impl_->hoverAreaIndex_].bodyRect;
      hasDirty = true;
    }
  }
  if (oldReadoutVisible != impl_->hoverReadoutVisible_ ||
      (impl_->hoverReadoutVisible_ &&
       oldReadoutPosition != impl_->hoverReadoutPosition_)) {
    const auto readoutDamage = [this](const QPoint &position) {
      return QRect(std::max(0, position.x() - 80), 0,
                   std::min(width(), 160), height());
    };
    if (oldReadoutVisible) {
      const QRect rect = readoutDamage(oldReadoutPosition);
      dirtyRect = hasDirty ? dirtyRect.united(rect) : rect;
      hasDirty = true;
    }
    if (impl_->hoverReadoutVisible_) {
      const QRect rect = readoutDamage(impl_->hoverReadoutPosition_);
      dirtyRect = hasDirty ? dirtyRect.united(rect) : rect;
      hasDirty = true;
    }
  }
  if (hasDirty) {
    update(dirtyRect.adjusted(-2.0, -2.0, 2.0, 2.0).toAlignedRect());
  }
  if (transitionHoverChanged) {
    touchTimelineVisuals();
  }
  if (impl_->panning_ && (event->buttons() & Qt::MiddleButton)) {
    const QPoint current = event->position().toPoint();
    const QPoint delta = current - impl_->lastPanPoint_;
    impl_->lastPanPoint_ = current;
    const bool horizontalOnly = impl_->panModifiers_ & Qt::ShiftModifier;
    const bool verticalOnly = impl_->panModifiers_ & Qt::AltModifier;
    if (!verticalOnly && delta.x() != 0) {
      setHorizontalOffset(impl_->horizontalOffset_ -
                          static_cast<double>(delta.x()));
    }
    if (!horizontalOnly && delta.y() != 0) {
      setVerticalOffset(std::max(0.0, impl_->verticalOffset_ -
                                          static_cast<double>(delta.y())));
    }
    event->accept();
    return;
  }
  QWidget::mouseMoveEvent(event);
}

void ArtifactTimelineTrackPainterView::mouseDoubleClickEvent(QMouseEvent *event) {
  if (!event || event->button() != Qt::LeftButton || !impl_) {
    QWidget::mouseDoubleClickEvent(event);
    return;
  }
  const double mouseX = event->position().x();
  const double mouseY = event->position().y();
  // Composition markers sit at the top ruler; double-click edits
  // comment / web link / tags / color in a single dialog.
  for (const auto &marker : impl_->compositionMarkers_) {
    const double x =
        marker.frame * impl_->pixelsPerFrame_ - impl_->horizontalOffset_;
    if (std::abs(mouseX - x) <= 6.0 && mouseY <= 16.0) {
      auto *service = ArtifactPlaybackService::instance();
      const FramePosition framePos(
          static_cast<int64_t>(std::llround(marker.frame)));
      ArtifactMarker *modelMarker = nullptr;
      if (service && service->inOutPoints()) {
        modelMarker = service->inOutPoints()->getMarkerAt(framePos);
      }
      const QString curComment =
          modelMarker ? modelMarker->comment() : marker.comment;
      const QString curLink = modelMarker ? modelMarker->webLink() : QString();
      const QStringList curTags = modelMarker ? modelMarker->tags() : QStringList();
      struct MarkerColorChoice {
        const char *name;
        const char *hex;
      };
      static const MarkerColorChoice kMarkerColors[] = {
          {"Red", "#D64550"}, {"Orange", "#E08A3C"}, {"Yellow", "#D8B13A"},
          {"Green", "#5FA860"}, {"Blue", "#4A7FD4"}, {"Purple", "#8A5FBF"},
          {"None", ""}};
      const QString curColorName =
          (modelMarker && modelMarker->color().isValid())
              ? modelMarker->color().name(QColor::HexRgb)
              : QString();
      QDialog markerDialog(this);
      markerDialog.setWindowTitle(
          tt("timeline.edit_marker_title", "Edit Marker"));
      auto *form = new QFormLayout(&markerDialog);
      auto *commentEdit = new QLineEdit(curComment, &markerDialog);
      form->addRow(tt("timeline.marker_comment_prompt", "Comment:"),
                   commentEdit);
      auto *linkEdit = new QLineEdit(curLink, &markerDialog);
      form->addRow(tt("timeline.marker_weblink_prompt", "Web Link:"),
                   linkEdit);
      auto *tagsEdit = new QLineEdit(
          curTags.join(QStringLiteral(", ")), &markerDialog);
      form->addRow(
          tt("timeline.marker_tags_prompt", "Tags (comma separated):"),
          tagsEdit);
      auto *colorCombo = new QComboBox(&markerDialog);
      int colorCurrent = static_cast<int>(std::size(kMarkerColors)) - 1;
      for (int ci = 0; ci < static_cast<int>(std::size(kMarkerColors)); ++ci) {
        colorCombo->addItem(QString::fromLatin1(kMarkerColors[ci].name));
        if (!curColorName.isEmpty() &&
            curColorName.compare(QString::fromLatin1(kMarkerColors[ci].hex),
                                 Qt::CaseInsensitive) == 0) {
          colorCurrent = ci;
        }
      }
      colorCombo->setCurrentIndex(colorCurrent);
      form->addRow(tt("timeline.marker_color_prompt", "Color:"), colorCombo);
      auto *buttons = new QDialogButtonBox(
          QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &markerDialog);
      form->addRow(buttons);
      connect(buttons, &QDialogButtonBox::accepted, &markerDialog,
              &QDialog::accept);
      connect(buttons, &QDialogButtonBox::rejected, &markerDialog,
              &QDialog::reject);
      if (markerDialog.exec() != QDialog::Accepted) {
        event->accept();
        return;
      }
      QString colorHex;
      const int colorIndex = colorCombo->currentIndex();
      if (colorIndex >= 0 &&
          colorIndex < static_cast<int>(std::size(kMarkerColors))) {
        colorHex = QString::fromLatin1(kMarkerColors[colorIndex].hex);
      }
      QStringList tags;
      const QStringList parts =
          tagsEdit->text().split(QLatin1Char(','));
      for (const auto &part : parts) {
        const QString tag = part.trimmed();
        if (!tag.isEmpty()) {
          tags.push_back(tag);
        }
      }
      if (service) {
        service->editMarkerAt(framePos, commentEdit->text(), linkEdit->text(),
                              tags, colorHex);
      }
      event->accept();
      return;
    }
  }
  // Layer markers on layer rows; double-click edits the marker.
  if (impl_->pixelsPerFrame_ > 0.0) {
    for (const auto& marker : impl_->layerMarkers_) {
      if (marker.trackIndex < 0 ||
          marker.trackIndex >= impl_->trackTops_.size()) {
        continue;
      }
      const int rowTop =
          trackTopAt(impl_->trackTops_, impl_->trackHeights_,
                     marker.trackIndex) -
          static_cast<int>(std::round(impl_->verticalOffset_));
      const int rowH =
          (marker.trackIndex >= 0 &&
           marker.trackIndex < impl_->trackHeights_.size())
              ? impl_->trackHeights_[marker.trackIndex]
              : kDefaultTrackHeight;
      const double x = marker.frame * impl_->pixelsPerFrame_ -
                       impl_->horizontalOffset_;
      if (std::abs(mouseX - x) > 6.0 || mouseY < rowTop ||
          mouseY > rowTop + rowH) {
        continue;
      }
      auto* service = ArtifactPlaybackService::instance();
      const FramePosition framePos(
          static_cast<int64_t>(std::llround(marker.frame)));
      ArtifactAbstractLayerPtr layer;
      if (auto* svc = ArtifactProjectService::instance()) {
        if (auto comp = svc->currentComposition().lock()) {
          layer = comp->layerById(marker.layerId);
        }
      }
      ArtifactMarker* modelMarker =
          layer ? layer->getMarkerAt(framePos) : nullptr;
      const QString curComment =
          modelMarker ? modelMarker->comment() : marker.comment;
      const QString curLink =
          modelMarker ? modelMarker->webLink() : QString();
      const QStringList curTags =
          modelMarker ? modelMarker->tags() : QStringList();
      struct MarkerColorChoice {
        const char* name;
        const char* hex;
      };
      static const MarkerColorChoice kMarkerColors[] = {
          {"Red", "#D64550"}, {"Orange", "#E08A3C"}, {"Yellow", "#D8B13A"},
          {"Green", "#5FA860"}, {"Blue", "#4A7FD4"}, {"Purple", "#8A5FBF"},
          {"None", ""}};
      const QString curColorName =
          (modelMarker && modelMarker->color().isValid())
              ? modelMarker->color().name(QColor::HexRgb)
              : QString();
      QDialog markerDialog(this);
      markerDialog.setWindowTitle(
          tt("timeline.edit_marker_title", "Edit Marker"));
      auto* form = new QFormLayout(&markerDialog);
      auto* commentEdit = new QLineEdit(curComment, &markerDialog);
      form->addRow(tt("timeline.marker_comment_prompt", "Comment:"),
                   commentEdit);
      auto* linkEdit = new QLineEdit(curLink, &markerDialog);
      form->addRow(tt("timeline.marker_weblink_prompt", "Web Link:"),
                   linkEdit);
      auto* tagsEdit = new QLineEdit(
          curTags.join(QStringLiteral(", ")), &markerDialog);
      form->addRow(
          tt("timeline.marker_tags_prompt", "Tags (comma separated):"),
          tagsEdit);
      auto* colorCombo = new QComboBox(&markerDialog);
      int colorCurrent = static_cast<int>(std::size(kMarkerColors)) - 1;
      for (int ci = 0; ci < static_cast<int>(std::size(kMarkerColors)); ++ci) {
        colorCombo->addItem(QString::fromLatin1(kMarkerColors[ci].name));
        if (!curColorName.isEmpty() &&
            curColorName.compare(QString::fromLatin1(kMarkerColors[ci].hex),
                                 Qt::CaseInsensitive) == 0) {
          colorCurrent = ci;
        }
      }
      colorCombo->setCurrentIndex(colorCurrent);
      form->addRow(tt("timeline.marker_color_prompt", "Color:"), colorCombo);
      auto* buttons = new QDialogButtonBox(
          QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &markerDialog);
      form->addRow(buttons);
      connect(buttons, &QDialogButtonBox::accepted, &markerDialog,
              &QDialog::accept);
      connect(buttons, &QDialogButtonBox::rejected, &markerDialog,
              &QDialog::reject);
      if (markerDialog.exec() == QDialog::Accepted) {
        QString colorHex;
        const int colorIndex = colorCombo->currentIndex();
        if (colorIndex >= 0 &&
            colorIndex < static_cast<int>(std::size(kMarkerColors))) {
          colorHex = QString::fromLatin1(kMarkerColors[colorIndex].hex);
        }
        QStringList tags;
        const QStringList parts =
            tagsEdit->text().split(QLatin1Char(','));
        for (const auto& part : parts) {
          const QString tag = part.trimmed();
          if (!tag.isEmpty()) {
            tags.push_back(tag);
          }
        }
        if (service) {
          service->editLayerMarkerAt(marker.layerId, framePos,
                                     commentEdit->text(), linkEdit->text(),
                                     tags, colorHex);
        }
      }
      event->accept();
      return;
    }
  }
  const auto markerHit = hitTestMarkers(impl_->keyframeMarkers_, impl_->trackHeights_,
                                        impl_->trackTops_, mouseX, mouseY,
                                        impl_->pixelsPerFrame_, impl_->horizontalOffset_,
                                        impl_->verticalOffset_);
  if (markerHit.markerIndex >= 0) {
    setFocus(Qt::MouseFocusReason);
    if (impl_->graphEditorToggleCallback_) {
      impl_->graphEditorToggleCallback_();
    }
    event->accept();
    return;
  }
  QWidget::mouseDoubleClickEvent(event);
}

void ArtifactTimelineTrackPainterView::mouseReleaseEvent(QMouseEvent *event) {
  // Any release may have committed visual data (drags, menus, toggles);
  // invalidate the GPU static cache once instead of auditing every path.
  touchTimelineVisuals();
  bool undoAccepted = true;
  if (event->button() == Qt::MiddleButton && impl_->panning_) {
    handleNavigationPan(event->button(), event->position(), event->buttons(),
                        event->modifiers());
    event->accept();
    return;
  }

  if (event->button() == Qt::LeftButton &&
      impl_->draggingLayerMarker_) {
    const int markerIndex = impl_->dragLayerMarkerIndex_;
    const int64_t origFrame = impl_->dragLayerMarkerOrigFrame_;
    const LayerID layerId = impl_->dragLayerMarkerLayerId_;
    impl_->draggingLayerMarker_ = false;
    impl_->dragLayerMarkerIndex_ = -1;
    setCursor(Qt::ArrowCursor);
    if (markerIndex >= 0 &&
        markerIndex < impl_->layerMarkers_.size()) {
      const int64_t newFrame = static_cast<int64_t>(std::llround(
          impl_->layerMarkers_[markerIndex].frame));
      if (newFrame != origFrame) {
        if (auto *service = ArtifactPlaybackService::instance()) {
          service->moveLayerMarkerAt(layerId, FramePosition(origFrame),
                                     FramePosition(newFrame));
        }
      }
    }
    event->accept();
    return;
  }

  if (event->button() == Qt::LeftButton &&
      impl_->draggingCompositionMarker_) {
    const int markerIndex = impl_->dragCompositionMarkerIndex_;
    const int64_t origFrame = impl_->dragCompositionMarkerOrigFrame_;
    impl_->draggingCompositionMarker_ = false;
    impl_->dragCompositionMarkerIndex_ = -1;
    setCursor(Qt::ArrowCursor);
    if (markerIndex >= 0 &&
        markerIndex < impl_->compositionMarkers_.size()) {
      const int64_t newFrame = static_cast<int64_t>(std::llround(
          impl_->compositionMarkers_[markerIndex].frame));
      if (newFrame != origFrame) {
        if (auto *service = ArtifactPlaybackService::instance()) {
          service->moveMarkerAt(FramePosition(origFrame),
                                FramePosition(newFrame));
        }
      }
    }
    event->accept();
    return;
  }

  if (event->button() == Qt::LeftButton &&
      impl_->audioFadeDragClipIndex_ >= 0) {
    const int clipIndex = impl_->audioFadeDragClipIndex_;
    const bool fadeIn = impl_->audioFadeDragIn_;
    const bool wasDragged = impl_->audioFadeDragging_;
    const double beforeFrames = impl_->audioFadeDragOrigFrames_;
    impl_->audioFadeDragClipIndex_ = -1;
    impl_->audioFadeDragging_ = false;
    impl_->audioFadeDragStartPoint_ = QPoint();
    setCursor(Qt::ArrowCursor);
    if (wasDragged && clipIndex >= 0 && clipIndex < impl_->clips_.size()) {
      auto &clip = impl_->clips_[clipIndex];
      bool commitSucceeded = false;
      if (auto *projectService = ArtifactProjectService::instance()) {
        if (const auto composition = projectService->currentComposition().lock()) {
          const auto layer = composition->layerById(clip.layerId);
          const auto audioLayer =
              ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer);
          const double fps = safeTimelineFrameRate(composition);
          if (audioLayer && fps > 0.0) {
            const QString propertyPath = fadeIn
                ? QStringLiteral("audio.fadeInSeconds")
                : QStringLiteral("audio.fadeOutSeconds");
            const double currentSeconds = fadeIn
                ? audioLayer->fadeInSeconds() : audioLayer->fadeOutSeconds();
            const double nextFrames = fadeIn
                ? clip.audioFadeInFrames : clip.audioFadeOutFrames;
            const double nextSeconds = std::max(0.0, nextFrames / fps);
            if (std::abs(nextSeconds - currentSeconds) <= 1e-6) {
              commitSucceeded = true;
            } else {
              auto command = std::make_unique<SetLayerPropertyValueCommand>(
                  layer, propertyPath, currentSeconds, nextSeconds,
                  fadeIn ? tt("timeline.set_audio_fade_in", "Set Audio Fade In")
                         : tt("timeline.set_audio_fade_out", "Set Audio Fade Out"));
              bool applied = false;
              if (auto *undoManager = UndoManager::instance()) {
                applied = undoManager->push(std::move(command));
              } else {
                command->redo();
                applied = command->lastOperationSucceeded();
              }
              commitSucceeded = applied;
            }
          }
        }
      }
      if (!commitSucceeded) {
        if (fadeIn) {
          clip.audioFadeInFrames = beforeFrames;
        } else {
          clip.audioFadeOutFrames = beforeFrames;
        }
      }
    }
    touchTimelineVisuals();
    update();
    event->accept();
    return;
  }

  if (event->button() == Qt::LeftButton && impl_->scrubDragging_) {
    impl_->scrubDragging_ = false;
    setCursor(Qt::ArrowCursor);
    event->accept();
    return;
  }

  if (event->button() == Qt::LeftButton && impl_->dragHandleMarkerIndex_ >= 0) {
    impl_->draggingHandle_ = false;
    impl_->dragHandleMarkerIndex_ = -1;
    impl_->dragHandleIncoming_ = false;
    impl_->dragMarkerStartPoint_ = QPoint();
    setCursor(Qt::PointingHandCursor);
    timelineDebugMessage(QStringLiteral("Adjusted bezier handle"));
    update();
    event->accept();
    return;
  }

  if (event->button() == Qt::LeftButton && impl_->dragMarkerIndex_ >= 0 &&
      !impl_->draggingMarker_) {
    const bool pendingSingleClick = impl_->pendingMarkerSingleClick_;
    const QString singleClickKey = impl_->pendingMarkerSingleClickKey_;
    const QString singleClickLabel = impl_->pendingMarkerSingleClickLabel_;
    const double singleClickFrame = impl_->pendingMarkerSingleClickFrame_;
    impl_->dragMarkerIndex_ = -1;
    impl_->dragMarkerSelectionIndices_.clear();
    impl_->dragMarkerSelectionOrigFrames_.clear();
    impl_->pendingMarkerSingleClick_ = false;
    impl_->pendingMarkerSingleClickKey_.clear();
    impl_->pendingMarkerSingleClickLabel_.clear();
    impl_->pendingMarkerSingleClickFrame_ = 0.0;
    if (pendingSingleClick && !singleClickKey.isEmpty()) {
      QSet<QString> nextSelection;
      nextSelection.insert(singleClickKey);
      if (applyMarkerSelectionSet(impl_->keyframeMarkers_,
                                  impl_->selectedMarkerKeys_, nextSelection)) {
        impl_->rebuildMarkerCaches();
        keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
        timelineDebugMessage(
            QStringLiteral("Selected keyframe at F%1 for %2")
                .arg(QString::number(singleClickFrame, 'f', 1))
                .arg(singleClickLabel));
      }
      update();
    }
    if (impl_->hoverMarkerIndex_ >= 0) {
      setCursor(Qt::PointingHandCursor);
    } else {
      setCursor(Qt::ArrowCursor);
    }
    event->accept();
    return;
  }

  if (event->button() == Qt::LeftButton && impl_->marqueeSelecting_) {
    impl_->pendingBackgroundPress_ = false;
    impl_->marqueeSelecting_ = false;
    impl_->marqueeSelectionRect_ = QRect();
    impl_->marqueeAnchorSelectionKeys_.clear();
    setCursor(Qt::ArrowCursor);
    update();
    event->accept();
    return;
  }

  if (event->button() == Qt::LeftButton && impl_->pendingBackgroundPress_) {
    impl_->pendingBackgroundPress_ = false;
    impl_->marqueeSelectionRect_ = QRect();
    impl_->marqueeAnchorSelectionKeys_.clear();
    const bool modifiedSelectionIntent =
        impl_->backgroundPressModifiers_ &
        (Qt::ControlModifier | Qt::ShiftModifier);
    if (!modifiedSelectionIntent && !impl_->selectedMarkerKeys_.isEmpty()) {
      clearKeyframeSelection();
    }
    if (modifiedSelectionIntent) {
      event->accept();
      return;
    }
    const double clickedFrame = (event->position().x() + impl_->horizontalOffset_) /
                                std::max<double>(0.001, static_cast<double>(impl_->pixelsPerFrame_));
    const double clamped =
        std::clamp(clickedFrame, 0.0,
                   std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)));
    ArtifactCore::globalEventBus().publish<TimelineSeekRequestedEvent>(
        TimelineSeekRequestedEvent{clamped});
    setCurrentFrame(clamped);
    event->accept();
    return;
  }

  if (event->button() == Qt::LeftButton && impl_->dragAreaIndex_ >= 0 &&
      impl_->dragAreaSelectionIndices_.size() >= 2) {
    ArtifactCompositionPtr composition;
    if (auto *svc = ArtifactProjectService::instance()) {
      composition = svc->currentComposition().lock();
    }
    QVector<KeyframeFrameMoveRequest> requests;
    QSet<QString> nextSelectionKeys;
    const int selectionCount =
        static_cast<int>(impl_->dragAreaSelectionIndices_.size());
    for (int i = 0; i < impl_->dragAreaSelectionIndices_.size(); ++i) {
      const int selectedIndex = impl_->dragAreaSelectionIndices_[i];
      if (selectedIndex < 0 || selectedIndex >= impl_->keyframeMarkers_.size() ||
          i >= impl_->dragAreaSelectionOrigFrames_.size()) {
        continue;
      }
      const auto marker = impl_->keyframeMarkers_[selectedIndex];
      const qint64 fromFrame =
          static_cast<qint64>(std::llround(impl_->dragAreaSelectionOrigFrames_[i]));
      const qint64 toFrame =
          static_cast<qint64>(std::llround(marker.frame));
      nextSelectionKeys.insert(
          keyframeSelectionKey(marker.layerId, marker.propertyPath, toFrame));
      if (fromFrame == toFrame) {
        continue;
      }
      requests.push_back(
          {marker.layerId, marker.propertyPath, fromFrame, toFrame});
    }

    const auto resetAreaDragState = [this]() {
      impl_->dragAreaIndex_ = -1;
      impl_->dragAreaPart_ = KeyframeAreaHitPart::None;
      impl_->dragAreaSelectionIndices_.clear();
      impl_->dragAreaSelectionOrigFrames_.clear();
      impl_->dragAreaOrigStartFrame_ = 0.0;
      impl_->dragAreaOrigEndFrame_ = 0.0;
      impl_->dragAreaPivotFrame_ = 0.0;
      impl_->dragAreaSnapLabel_.clear();
      impl_->dragAreaValue_.clear();
    };

    if (composition && !requests.isEmpty()) {
      QVector<KeyframePropertyRef> refs;
      refs.reserve(requests.size());
      for (const auto &request : requests) {
        refs.push_back({request.layerId, request.propertyPath});
      }
      const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
      auto afterSnapshots = beforeSnapshots;
      const int64_t scale = timelineFrameRateScale(composition);
      for (auto &snapshot : afterSnapshots) {
        for (const auto &request : requests) {
          if (snapshot.layerId != request.layerId ||
              snapshot.propertyPath != request.propertyPath) {
            continue;
          }
          const RationalTime fromTime(request.fromFrame, scale);
          const RationalTime toTime(request.toFrame, scale);
          auto it = std::find_if(snapshot.keyframes.begin(), snapshot.keyframes.end(),
                                 [&fromTime](const ArtifactCore::KeyFrame &keyframe) {
                                   return keyframe.time == fromTime;
                                 });
          if (it != snapshot.keyframes.end()) {
            it->time = toTime;
          }
        }
        std::sort(snapshot.keyframes.begin(), snapshot.keyframes.end(),
                  [](const ArtifactCore::KeyFrame &lhs,
                     const ArtifactCore::KeyFrame &rhs) {
                    return lhs.time < rhs.time;
                  });
      }

        if (auto *mgr = UndoManager::instance()) {
        QPointer<ArtifactTimelineTrackPainterView> self(this);
        const auto trackRows = impl_->trackRows_;
        const QSet<QString> beforeSelectionKeys = impl_->selectedMarkerKeys_;
        const QSet<QString> afterSelectionKeys = nextSelectionKeys;
        undoAccepted = mgr->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
            impl_->dragAreaPart_ == KeyframeAreaHitPart::Body
                ? QStringLiteral("Move Keyframe Area")
                : QStringLiteral("Resize Keyframe Area"),
            TimelineKeyframeSnapshotCommand::Operation{
            [self, composition, afterSnapshots, afterSelectionKeys, trackRows]() {
              const bool applied =
                  applyKeyframePropertySnapshots(composition, afterSnapshots);
              if (!self) {
                return applied;
              }
              ArtifactLayerSelectionManager *selectionManager = nullptr;
              if (auto *app = ArtifactApplicationManager::instance()) {
                selectionManager = app->layerSelectionManager();
              }
              self->syncSelectionState(composition, selectionManager, trackRows, true);
              self->setSelectedKeyframeKeys(afterSelectionKeys);
              return applied;
            }},
            TimelineKeyframeSnapshotCommand::Operation{
            [self, composition, beforeSnapshots, beforeSelectionKeys, trackRows]() {
              const bool applied =
                  applyKeyframePropertySnapshots(composition, beforeSnapshots);
              if (!self) {
                return applied;
              }
              ArtifactLayerSelectionManager *selectionManager = nullptr;
              if (auto *app = ArtifactApplicationManager::instance()) {
                selectionManager = app->layerSelectionManager();
              }
              self->syncSelectionState(composition, selectionManager, trackRows, true);
              self->setSelectedKeyframeKeys(beforeSelectionKeys);
              return applied;
            }}));
      }

      if (!undoAccepted) {
        applyKeyframePropertySnapshots(composition, beforeSnapshots);
        nextSelectionKeys = impl_->selectedMarkerKeys_;
      } else {
        applyKeyframePropertySnapshots(composition, afterSnapshots);
      }
      ArtifactLayerSelectionManager *selectionManager = nullptr;
      if (auto *app = ArtifactApplicationManager::instance()) {
        selectionManager = app->layerSelectionManager();
      }
      syncSelectionState(composition, selectionManager, impl_->trackRows_, true);
      setSelectedKeyframeKeys(nextSelectionKeys);
      if (undoAccepted && impl_->proportionalEditingEnabled_ && selectionCount > 2) {
        timelineDebugMessage(
            QStringLiteral("%1 keyframe area with proportional falloff (radius %2f)")
                .arg(impl_->dragAreaPart_ == KeyframeAreaHitPart::Body
                         ? QStringLiteral("Moved")
                         : QStringLiteral("Resized"))
                .arg(QString::number(impl_->proportionalEditRadius_, 'f', 1)));
      } else if (undoAccepted) {
        timelineDebugMessage(
            impl_->dragAreaPart_ == KeyframeAreaHitPart::Body
                ? QStringLiteral("Moved keyframe area")
                : QStringLiteral("Resized keyframe area"));
      }
    } else if (!nextSelectionKeys.isEmpty()) {
      applyMarkerSelectionSet(impl_->keyframeMarkers_, impl_->selectedMarkerKeys_,
                              nextSelectionKeys);
      impl_->rebuildMarkerCaches();
      keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
    }

    resetAreaDragState();
    updateHoverToolTip(this, event->globalPosition().toPoint(), QString(),
                       impl_->hoverToolTipText_);
    if (impl_->hoverAreaIndex_ >= 0) {
      setCursor(Qt::OpenHandCursor);
    } else {
      setCursor(Qt::ArrowCursor);
    }
    update();
    event->accept();
    return;
  }

  if (event->button() == Qt::LeftButton && impl_->draggingMarker_ &&
      impl_->dragMarkerIndex_ >= 0 &&
      impl_->dragMarkerIndex_ < impl_->keyframeMarkers_.size()) {
    ArtifactCompositionPtr composition;
    if (auto *svc = ArtifactProjectService::instance()) {
      composition = svc->currentComposition().lock();
    }
    const double targetFrame = std::clamp(
        impl_->dragMarkerTargetFrame_, 0.0,
        std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)));
    const double deltaFrames = targetFrame - impl_->dragMarkerOrigFrame_;
    struct DragMoveRequest {
      LayerID layerId;
      QString propertyPath;
      qint64 fromFrame = -1;
      qint64 toFrame = -1;
    };

    QVector<DragMoveRequest> requests;
    requests.reserve(impl_->dragMarkerSelectionIndices_.size());
    QSet<QString> nextSelectedKeys = impl_->selectedMarkerKeys_;
    const int selectionCount =
        static_cast<int>(impl_->dragMarkerSelectionIndices_.size());
    const bool valueChanged = impl_->dragMarkerValueChanged_;
    for (int i = 0; i < impl_->dragMarkerSelectionIndices_.size(); ++i) {
      const int selectedIndex = impl_->dragMarkerSelectionIndices_[i];
      if (selectedIndex < 0 || selectedIndex >= impl_->keyframeMarkers_.size() ||
          i >= impl_->dragMarkerSelectionOrigFrames_.size()) {
        continue;
      }
      const auto marker = impl_->keyframeMarkers_[selectedIndex];
      const double originalFrame = impl_->dragMarkerSelectionOrigFrames_[i];
      const double markerDeltaFrames = proportionalTimelineDelta(
          originalFrame, impl_->dragMarkerOrigFrame_, deltaFrames,
          impl_->proportionalEditingEnabled_, impl_->proportionalEditRadius_,
          selectionCount);
      const double newFrame = std::clamp(
          originalFrame + markerDeltaFrames, 0.0,
          std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)));
      const qint64 fromFrame =
          static_cast<qint64>(std::llround(originalFrame));
      const qint64 toFrame = static_cast<qint64>(std::llround(newFrame));
      if (fromFrame == toFrame) {
        continue;
      }
      const QString oldKey = keyframeSelectionKey(
          marker.layerId, marker.propertyPath, fromFrame);
      const QString newKey =
          keyframeSelectionKey(marker.layerId, marker.propertyPath, toFrame);
      nextSelectedKeys.remove(oldKey);
      nextSelectedKeys.insert(newKey);
      requests.push_back(
          DragMoveRequest{marker.layerId, marker.propertyPath, fromFrame, toFrame});
    }
    const bool hasFrameChanges = !requests.isEmpty();
    const bool hasValueChanges = valueChanged;
    if (!composition) {
      for (int i = 0; i < impl_->dragMarkerSelectionIndices_.size(); ++i) {
        const int selectedIndex = impl_->dragMarkerSelectionIndices_[i];
        if (selectedIndex < 0 || selectedIndex >= impl_->keyframeMarkers_.size()) {
          continue;
        }
        if (i < impl_->dragMarkerSelectionOrigFrames_.size()) {
          impl_->keyframeMarkers_[selectedIndex].frame =
              impl_->dragMarkerSelectionOrigFrames_[i];
        }
        if (i < impl_->dragMarkerSelectionOrigValues_.size()) {
          impl_->keyframeMarkers_[selectedIndex].value =
              impl_->dragMarkerSelectionOrigValues_[i];
        }
      }
      impl_->draggingMarker_ = false;
      impl_->dragMarkerIndex_ = -1;
      impl_->dragMarkerSelectionIndices_.clear();
      impl_->dragMarkerSelectionOrigFrames_.clear();
      impl_->dragMarkerSelectionOrigValues_.clear();
      impl_->dragMarkerSelectionOrigTypes_.clear();
      impl_->dragMarkerBeforeSnapshots_.clear();
      impl_->dragMarkerValueChanged_ = false;
      impl_->dragMarkerTargetFrame_ = 0.0;
      impl_->dragMarkerLastPaintFrame_ = std::numeric_limits<qint64>::min();
      impl_->dragMarkerSnapLabel_.clear();
      impl_->pendingMarkerSingleClick_ = false;
      impl_->pendingMarkerSingleClickKey_.clear();
      impl_->pendingMarkerSingleClickLabel_.clear();
      impl_->pendingMarkerSingleClickFrame_ = 0.0;
      update();
      event->accept();
      return;
    }
    if (hasFrameChanges || hasValueChanges) {
      if (composition && !impl_->dragMarkerBeforeSnapshots_.isEmpty()) {
        const auto beforeSnapshots = impl_->dragMarkerBeforeSnapshots_;
      auto afterSnapshots = beforeSnapshots;
      const int64_t scale = timelineFrameRateScale(composition);
        const bool smoothDraggedKeyframes =
            (event->modifiers() & Qt::AltModifier) &&
            !(event->modifiers() & Qt::ControlModifier);
        auto snapshotFor = [&afterSnapshots](const LayerID &layerId,
                                             const QString &propertyPath)
            -> KeyframePropertySnapshot * {
          auto it = std::find_if(afterSnapshots.begin(), afterSnapshots.end(),
                                 [&layerId, &propertyPath](const KeyframePropertySnapshot &snapshot) {
                                   return snapshot.layerId == layerId &&
                                          snapshot.propertyPath == propertyPath;
                                 });
          return it != afterSnapshots.end() ? &(*it) : nullptr;
        };
        for (int i = 0; i < impl_->dragMarkerSelectionIndices_.size(); ++i) {
          const int selectedIndex = impl_->dragMarkerSelectionIndices_[i];
          if (selectedIndex < 0 || selectedIndex >= impl_->keyframeMarkers_.size() ||
              i >= impl_->dragMarkerSelectionOrigFrames_.size()) {
            continue;
          }
          const auto &marker = impl_->keyframeMarkers_[selectedIndex];
          auto *snapshot = snapshotFor(marker.layerId, marker.propertyPath);
          if (!snapshot) {
            continue;
          }
          const qint64 fromFrame =
              static_cast<qint64>(std::llround(impl_->dragMarkerSelectionOrigFrames_[i]));
          const qint64 toFrame =
              static_cast<qint64>(std::llround(marker.frame));
          const RationalTime fromTime(fromFrame, scale);
          const RationalTime toTime(toFrame, scale);
          auto keyframeIt = std::find_if(
              snapshot->keyframes.begin(), snapshot->keyframes.end(),
              [&fromTime](const ArtifactCore::KeyFrame &keyframe) {
                return keyframe.time == fromTime;
              });
          if (keyframeIt == snapshot->keyframes.end()) {
            continue;
          }
          keyframeIt->time = toTime;
          if (!hasValueChanges ||
              i >= impl_->dragMarkerSelectionOrigValues_.size()) {
            continue;
          }
          const QVariant &previewValue = marker.value;
          const QVariant &originalValue = impl_->dragMarkerSelectionOrigValues_[i];
          if (previewValue.isValid() && previewValue != originalValue) {
            keyframeIt->value = previewValue;
          }
          if (smoothDraggedKeyframes) {
            float cp1x = 0.42f;
            float cp1y = 0.0f;
            float cp2x = 0.58f;
            float cp2y = 1.0f;
            if (tryComputeEasyEaseHandles(snapshot->keyframes, *keyframeIt,
                                           true, true, cp1x, cp1y, cp2x, cp2y)) {
              keyframeIt->interpolation = ArtifactCore::InterpolationType::Bezier;
              keyframeIt->cp1_x = cp1x;
              keyframeIt->cp1_y = cp1y;
              keyframeIt->cp2_x = cp2x;
              keyframeIt->cp2_y = cp2y;
            }
          }
        }
        for (auto &snapshot : afterSnapshots) {
          std::sort(snapshot.keyframes.begin(), snapshot.keyframes.end(),
                    [](const ArtifactCore::KeyFrame &lhs,
                       const ArtifactCore::KeyFrame &rhs) {
                      return lhs.time < rhs.time;
                    });
        }

        if (auto *mgr = UndoManager::instance()) {
          QPointer<ArtifactTimelineTrackPainterView> self(this);
          const auto trackRows = impl_->trackRows_;
          const QSet<QString> beforeSelectionKeys = impl_->selectedMarkerKeys_;
          const QSet<QString> afterSelectionKeys = nextSelectedKeys;
          const QString undoLabel =
              hasFrameChanges && hasValueChanges
                  ? QStringLiteral("Move Keyframes")
                  : (hasValueChanges
                         ? QStringLiteral("Adjust Keyframe Values")
                         : QStringLiteral("Move Keyframes"));
          undoAccepted = mgr->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
              undoLabel,
              TimelineKeyframeSnapshotCommand::Operation{
              [self, composition, afterSnapshots, afterSelectionKeys, trackRows]() {
                const bool applied =
                    applyKeyframePropertySnapshots(composition, afterSnapshots);
                if (!self) {
                  return applied;
                }
                ArtifactLayerSelectionManager *selectionManager = nullptr;
                if (auto *app = ArtifactApplicationManager::instance()) {
                  selectionManager = app->layerSelectionManager();
                }
                self->syncSelectionState(composition, selectionManager, trackRows, true);
                self->setSelectedKeyframeKeys(afterSelectionKeys);
                return applied;
              }},
              TimelineKeyframeSnapshotCommand::Operation{
              [self, composition, beforeSnapshots, beforeSelectionKeys, trackRows]() {
                const bool applied =
                    applyKeyframePropertySnapshots(composition, beforeSnapshots);
                if (!self) {
                  return applied;
                }
                ArtifactLayerSelectionManager *selectionManager = nullptr;
                if (auto *app = ArtifactApplicationManager::instance()) {
                  selectionManager = app->layerSelectionManager();
                }
                self->syncSelectionState(composition, selectionManager, trackRows, true);
                self->setSelectedKeyframeKeys(beforeSelectionKeys);
                return applied;
              }}));
        }

        if (!undoAccepted) {
          applyKeyframePropertySnapshots(composition, beforeSnapshots);
          nextSelectedKeys = impl_->selectedMarkerKeys_;
        } else {
          applyKeyframePropertySnapshots(composition, afterSnapshots);
        }
        ArtifactLayerSelectionManager *selectionManager = nullptr;
        if (auto *app = ArtifactApplicationManager::instance()) {
          selectionManager = app->layerSelectionManager();
        }
        syncSelectionState(composition, selectionManager, impl_->trackRows_, true);
        setSelectedKeyframeKeys(nextSelectedKeys);
      }
      applyMarkerSelectionSet(impl_->keyframeMarkers_, impl_->selectedMarkerKeys_,
                              nextSelectedKeys);
      impl_->rebuildMarkerCaches();
      keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
       if (undoAccepted && hasFrameChanges) {
        for (const auto &request : requests) {
          keyframeMoveRequested(request.layerId, request.propertyPath,
                                       request.fromFrame, request.toFrame);
        }
      }
       if (undoAccepted && hasFrameChanges) {
        if (impl_->proportionalEditingEnabled_ && selectionCount > 1) {
          timelineDebugMessage(
              QStringLiteral("Dragged %1 %2 with proportional falloff (radius %3f)")
                  .arg(requests.size())
                  .arg(formatKeyframeNoun(requests.size()))
                  .arg(QString::number(impl_->proportionalEditRadius_, 'f', 1)));
        } else {
          timelineDebugMessage(
              QStringLiteral("Dragged %1 %3 by %2 %4")
                  .arg(requests.size())
                  .arg(QString::number(
                      static_cast<qint64>(std::llround(deltaFrames))))
                  .arg(formatKeyframeNoun(requests.size()))
                  .arg(formatFrameUnit(static_cast<qint64>(std::llround(deltaFrames)))));
        }
       } else if (undoAccepted && hasValueChanges) {
        timelineDebugMessage(QStringLiteral("Adjusted keyframe values"));
      }
    }
    impl_->draggingMarker_ = false;
    impl_->dragMarkerIndex_ = -1;
    impl_->dragMarkerSelectionIndices_.clear();
    impl_->dragMarkerSelectionOrigFrames_.clear();
    impl_->dragMarkerSelectionOrigValues_.clear();
    impl_->dragMarkerSelectionOrigTypes_.clear();
    impl_->dragMarkerBeforeSnapshots_.clear();
    impl_->dragMarkerValueChanged_ = false;
    impl_->dragMarkerTargetFrame_ = 0.0;
    impl_->dragMarkerLastPaintFrame_ = std::numeric_limits<qint64>::min();
    impl_->dragMarkerSnapLabel_.clear();
    impl_->pendingMarkerSingleClick_ = false;
    impl_->pendingMarkerSingleClickKey_.clear();
    impl_->pendingMarkerSingleClickLabel_.clear();
    impl_->pendingMarkerSingleClickFrame_ = 0.0;
    updateHoverToolTip(this, event->globalPosition().toPoint(), QString(),
                       impl_->hoverToolTipText_);
    if (impl_->hoverMarkerIndex_ >= 0) {
      setCursor(Qt::PointingHandCursor);
    } else {
      setCursor(Qt::ArrowCursor);
    }
    update();
    event->accept();
    return;
  }

  if (event->button() == Qt::LeftButton && impl_->dragMode_ != DragMode::None) {
    const int idx = impl_->dragClipIndex_;
    if (idx >= 0 && idx < impl_->clips_.size()) {
      const auto &clip = impl_->clips_[idx];
      if (impl_->dragMode_ == DragMode::MoveBody)
        clipMoved(clip.clipId, clip.startFrame);
      else if (impl_->dragMode_ == DragMode::SlideBody)
        clipSlid(clip.clipId, clip.startFrame);
      else
        clipResized(clip.clipId, clip.startFrame, clip.durationFrame);
    }
    impl_->dragMode_ = DragMode::None;
    impl_->dragClipIndex_ = -1;
    switch (impl_->hoverEdge_) {
    case DragMode::ResizeLeft:
    case DragMode::ResizeRight:
      setCursor(Qt::SizeHorCursor);
      break;
    case DragMode::MoveBody:
    case DragMode::SlideBody:
      setCursor(Qt::OpenHandCursor);
      break;
    default:
      setCursor(Qt::ArrowCursor);
      break;
    }
    event->accept();
    return;
  }
  QWidget::mouseReleaseEvent(event);
}

void ArtifactTimelineTrackPainterView::contextMenuEvent(
    QContextMenuEvent *event) {
  if (!event) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }

  const double mouseX = static_cast<double>(event->pos().x());
  const double mouseY = static_cast<double>(event->pos().y());
  const DragMode ctxBodyMode = (impl_->activeTool_ == ToolType::Slide)
                                   ? DragMode::SlideBody
                                   : DragMode::MoveBody;
  const auto clipHit = hitTestClips(
      impl_->clips_, impl_->trackHeights_, impl_->trackTops_, mouseX, mouseY,
      impl_->pixelsPerFrame_, impl_->horizontalOffset_, impl_->verticalOffset_, ctxBodyMode);
  const bool clipUnderCursor = clipHit.mode != DragMode::None &&
                               clipHit.clipIndex >= 0 &&
                               clipHit.clipIndex < impl_->clips_.size();
  const auto markerHit = hitTestMarkers(
      impl_->keyframeMarkers_, impl_->trackHeights_, impl_->trackTops_, mouseX,
      mouseY, impl_->pixelsPerFrame_, impl_->horizontalOffset_,
      impl_->verticalOffset_);
  const bool markerUnderCursor =
      markerHit.markerIndex >= 0 &&
      markerHit.markerIndex < impl_->keyframeMarkers_.size();
  const auto keyframeAreas = impl_->ensureKeyframeAreaCache();
  const auto areaHit = hitTestKeyframeAreas(keyframeAreas, mouseX, mouseY);
  const bool areaUnderCursor =
      areaHit.areaIndex >= 0 && areaHit.areaIndex < keyframeAreas.size();

  LayerID targetLayerId;
  QString targetPropertyPath;
  if (markerUnderCursor) {
    const auto &marker = impl_->keyframeMarkers_[markerHit.markerIndex];
    targetLayerId = marker.layerId;
    targetPropertyPath = marker.propertyPath.trimmed();
  } else if (clipUnderCursor) {
    targetLayerId = impl_->clips_[clipHit.clipIndex].layerId;
  } else if (const auto trackIndex =
                 trackIndexAt(impl_->trackHeights_, impl_->trackTops_, mouseY,
                               impl_->verticalOffset_);
             trackIndex.has_value()) {
    if (*trackIndex >= 0 && *trackIndex < impl_->trackRows_.size()) {
      const auto &row = impl_->trackRows_.at(*trackIndex);
      targetLayerId = row.layerId;
      if (row.kind == TimelineRowKind::Property) {
        targetPropertyPath = row.propertyPath.trimmed();
      }
    }
    if (targetLayerId.isNil()) {
      for (const auto &clip : impl_->clips_) {
        if (clip.trackIndex == *trackIndex) {
          targetLayerId = clip.layerId;
          break;
        }
      }
    }
  }

  LayerID fallbackLayerId = impl_->contextLayerId_;
  if (fallbackLayerId.isNil()) {
    if (auto *app = ArtifactApplicationManager::instance()) {
      if (auto *selection = app->layerSelectionManager()) {
        if (auto currentLayer = selection->currentLayer()) {
          fallbackLayerId = currentLayer->id();
        }
      }
    }
  }

  if (targetLayerId.isNil() && !fallbackLayerId.isNil()) {
    targetLayerId = fallbackLayerId;
  }
  if (targetPropertyPath.isEmpty() && !impl_->contextPropertyPath_.isEmpty() &&
      (impl_->contextLayerId_.isNil() || targetLayerId.isNil() ||
       impl_->contextLayerId_ == targetLayerId)) {
    targetPropertyPath = impl_->contextPropertyPath_;
  }

  const bool canEditFocusedProperty =
      composition && !targetLayerId.isNil() && !targetPropertyPath.isEmpty();
  if (!canEditFocusedProperty && !clipUnderCursor && !markerUnderCursor &&
      !areaUnderCursor) {
    event->ignore();
    return;
  }

  const qint64 contextFrame = static_cast<qint64>(std::llround(std::clamp(
      (mouseX + impl_->horizontalOffset_) /
          std::max<double>(0.001, static_cast<double>(impl_->pixelsPerFrame_)),
      0.0, std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)))));

  QMenu menu(this);
  QAction *jumpToMarkerAct = nullptr;
  if (markerUnderCursor) {
    const auto &marker = impl_->keyframeMarkers_[markerHit.markerIndex];
     const QString label =
         marker.label.isEmpty() ? tt("timeline.marker", "Keyframe") : marker.label;
     jumpToMarkerAct = menu.addAction(tt("timeline.jump_to_marker", "Jump to %1").arg(label));
     setActionIcon(jumpToMarkerAct, QStringLiteral("timeline_keyframe_select"));
   }
  QAction *addLayerMarkerAct = nullptr;
  if (composition && !targetLayerId.isNil()) {
    addLayerMarkerAct =
        menu.addAction(tt("timeline.add_layer_marker", "Add Layer Marker"));
  }
  QAction *addKeyframeAct = nullptr;
  QAction *addSoftKeyframeAct = nullptr;
  QAction *removeKeyframeAct = nullptr;
  QAction *editSourceTextAct = nullptr;
  const bool isSourceTextProperty =
      targetPropertyPath.compare(QStringLiteral("text.value"), Qt::CaseInsensitive) == 0;
  if (canEditFocusedProperty) {
    menu.addSeparator();
    if (isSourceTextProperty) {
      editSourceTextAct = menu.addAction(
          tt("timeline.edit_source_text_at_playhead",
             "Edit Source Text at Playhead..."));
      setActionIcon(editSourceTextAct,
                    QStringLiteral("timeline_keyframe_interpolation"));
    }
    addKeyframeAct = menu.addAction(
        isSourceTextProperty
            ? tt("timeline.add_source_text_keyframe_at_playhead",
                 "Add Source Text Keyframe at Playhead")
            : tt("timeline.add_keyframe_at_playhead", "Add Keyframe at Playhead"));
    removeKeyframeAct =
        menu.addAction(isSourceTextProperty
                           ? tt("timeline.remove_source_text_keyframe_at_playhead",
                                "Remove Source Text Keyframe at Playhead")
                           : tt("timeline.remove_keyframe_at_playhead",
                                "Remove Keyframe at Playhead"));
    setActionIcon(addKeyframeAct, QStringLiteral("timeline_keyframe_add"));
    addSoftKeyframeAct = menu.addAction(
        tt("timeline.add_soft_keyframe", "Add Soft Keyframe Here"));
    setActionIcon(addSoftKeyframeAct, QStringLiteral("timeline_keyframe_add"));
    setActionIcon(removeKeyframeAct, QStringLiteral("timeline_keyframe_remove"));
  }

  const QVector<KeyframeMarkerVisual> selectedMarkers = selectedKeyframeMarkers();
  auto selectedMarkersAreNumeric = [&](const QVector<KeyframeMarkerVisual> &markers) {
    if (markers.isEmpty()) {
      return false;
    }
    if (!composition) {
      return false;
    }
    for (const auto &marker : markers) {
      const auto layer = composition->layerById(marker.layerId);
      if (!layer) {
        return false;
      }
      const auto property = findLayerPropertyByPath(layer, marker.propertyPath);
      if (!property) {
        return false;
      }
      const auto type = property->getType();
      if (type != ArtifactCore::PropertyType::Float &&
          type != ArtifactCore::PropertyType::Integer) {
        return false;
      }
    }
    return true;
  };
  QAction *selectAreaAct = nullptr;
  QAction *deleteAreaPointsAct = nullptr;
  QAction *setAreaValueAct = nullptr;
  if (areaUnderCursor) {
    menu.addSeparator();
    selectAreaAct = menu.addAction(tt("timeline.select_area", "Select Area"));
    deleteAreaPointsAct =
        menu.addAction(tt("timeline.delete_area_points", "Delete Area Points"));
    const auto &area = keyframeAreas[areaHit.areaIndex];
    bool numericArea = false;
    area.value.toDouble(&numericArea);
    if (numericArea) {
      setAreaValueAct =
          menu.addAction(tt("timeline.set_area_value", "Set Area Value..."));
      setActionIcon(setAreaValueAct, QStringLiteral("timeline_keyframe_interpolation"));
    }
    setActionIcon(selectAreaAct, QStringLiteral("timeline_keyframe_select"));
    setActionIcon(deleteAreaPointsAct, QStringLiteral("timeline_keyframe_remove"));
  }
  QVector<KeyframeMarkerVisual> interpolationTargets = selectedMarkers;
  if (interpolationTargets.isEmpty() && markerUnderCursor) {
    interpolationTargets.push_back(impl_->keyframeMarkers_[markerHit.markerIndex]);
  }
  QVector<KeyframeMarkerVisual> cleanTargets = selectedMarkers;
  if (cleanTargets.isEmpty() && markerUnderCursor) {
    cleanTargets.push_back(impl_->keyframeMarkers_[markerHit.markerIndex]);
  }
  const QVector<KeyframePropertyRef> cleanTargetRefs =
      collectPropertyRefsFromMarkers(cleanTargets);
  const bool hasKeyframeTarget = markerUnderCursor || !selectedMarkers.isEmpty();
  QAction *selectSamePropertyKeyframesAct = nullptr;
  QAction *selectNeighborKeyframesAct = nullptr;
  if (hasKeyframeTarget) {
    menu.addSeparator();
    selectSamePropertyKeyframesAct =
        menu.addAction(tt("timeline.select_same_property_keyframes", "Select Same Property Keyframes"));
    selectNeighborKeyframesAct =
        menu.addAction(tt("timeline.select_neighbor_keyframes", "Select Neighbor Keyframes"));
    setActionIcon(selectSamePropertyKeyframesAct, QStringLiteral("timeline_keyframe_select"));
    setActionIcon(selectNeighborKeyframesAct, QStringLiteral("timeline_keyframe_select"));
  }
  QAction *duplicateSelectedKeyframesAct = nullptr;
  if (hasKeyframeTarget) {
    duplicateSelectedKeyframesAct =
        menu.addAction(tt("timeline.duplicate_keyframes_here", "Duplicate Keyframes Here"));
    setActionIcon(duplicateSelectedKeyframesAct, QStringLiteral("timeline_keyframe_duplicate"));
  }
  QAction *shrinkSelectedKeyframesAct = nullptr;
  QAction *stretchSelectedKeyframesAct = nullptr;
  QAction *reverseSelectedKeyframesAct = nullptr;
  QAction *reverseAllCurrentLayerKeyframesAct = nullptr;
  QAction *reverseAllSelectedLayersKeyframesAct = nullptr;
  QAction *reverseAllCompositionKeyframesAct = nullptr;
  QAction *normalizeSelectedKeyframesAct = nullptr;
  QAction *moveSelectedKeyframesToPlayheadAct = nullptr;
  QAction *fitSelectedKeyframesToWorkAreaAct = nullptr;
  QAction *scaleSelectedKeyframesAct = nullptr;
  QAction *offsetSelectedKeyframesAct = nullptr;
  QAction *setSelectedKeyframeValueAct = nullptr;
  if (!selectedMarkers.isEmpty()) {
    QMenu *editMenu = menu.addMenu(tt("timeline.keyframe_edit", "Keyframe Edit"));
    setMenuIcon(editMenu, QStringLiteral("timeline_keyframe_interpolation"));
    shrinkSelectedKeyframesAct = editMenu->addAction(tt("timeline.shrink_keys", "Shrink Keys"));
    stretchSelectedKeyframesAct = editMenu->addAction(tt("timeline.stretch_keys", "Stretch Keys"));
    reverseSelectedKeyframesAct = editMenu->addAction(tt("timeline.reverse_keys", "Reverse Keys"));
    reverseAllCurrentLayerKeyframesAct =
        editMenu->addAction(tt("timeline.reverse_all_layer_keys", "Reverse All Keys in Layer"));
    reverseAllSelectedLayersKeyframesAct =
        editMenu->addAction(tt("timeline.reverse_all_selected_layer_keys", "Reverse All Keys in Selected Layers"));
    reverseAllCompositionKeyframesAct =
        editMenu->addAction(tt("timeline.reverse_all_comp_keys", "Reverse All Keys in Composition"));
    normalizeSelectedKeyframesAct = editMenu->addAction(tt("timeline.normalize_duration", "Normalize Duration"));
    moveSelectedKeyframesToPlayheadAct =
        editMenu->addAction(tt("timeline.move_keys_to_playhead", "Move Keys to Playhead"));
    fitSelectedKeyframesToWorkAreaAct =
        editMenu->addAction(tt("timeline.fit_keys_to_work_area", "Fit Keys to Work Area"));
    if (selectedMarkersAreNumeric(selectedMarkers)) {
      setSelectedKeyframeValueAct =
          editMenu->addAction(tt("timeline.set_keyframe_value", "Set Keyframe Value..."));
      setActionIcon(setSelectedKeyframeValueAct, QStringLiteral("timeline_keyframe_interpolation"));
    }
    scaleSelectedKeyframesAct = editMenu->addAction(tt("timeline.scale_values", "Scale Values"));
    offsetSelectedKeyframesAct = editMenu->addAction(tt("timeline.offset_values", "Offset Values"));
  }
  QAction *distributeSelectedKeyframesAct = nullptr;
  QAction *repeatSelectedKeyframesAct = nullptr;
  if (selectedMarkers.size() >= 2) {
    QMenu *arrangeMenu = menu.addMenu(tt("timeline.arrange", "Arrange"));
    setMenuIcon(arrangeMenu, QStringLiteral("timeline_keyframe_interpolation"));
    distributeSelectedKeyframesAct =
        arrangeMenu->addAction(tt("timeline.distribute_evenly", "Distribute Evenly"));
    repeatSelectedKeyframesAct =
        arrangeMenu->addAction(tt("timeline.repeat_pattern", "Repeat Pattern..."));
    setActionIcon(distributeSelectedKeyframesAct, QStringLiteral("timeline_keyframe_interpolation"));
    setActionIcon(repeatSelectedKeyframesAct, QStringLiteral("timeline_keyframe_duplicate"));
  } else if (hasKeyframeTarget) {
    menu.addSeparator();
    repeatSelectedKeyframesAct =
        menu.addAction(tt("timeline.repeat_pattern", "Repeat Pattern..."));
    setActionIcon(repeatSelectedKeyframesAct, QStringLiteral("timeline_keyframe_duplicate"));
  }
  QAction *keyPatternDialogAct = nullptr;
  if (canEditFocusedProperty) {
    keyPatternDialogAct = menu.addAction(tt("timeline.key_pattern_dialog", "Key Pattern Dialog"));
    setActionIcon(keyPatternDialogAct, QStringLiteral("timeline_keyframe_interpolation"));
  }
  QAction *copySelectedKeyframesAct = nullptr;
  QAction *cutSelectedKeyframesAct = nullptr;
  QAction *pasteKeyframesAct = nullptr;
  if (hasKeyframeTarget) {
    copySelectedKeyframesAct =
        menu.addAction(tt("timeline.copy_selected_keyframes", "Copy Selected Keyframes"));
    cutSelectedKeyframesAct =
        menu.addAction(tt("timeline.cut_selected_keyframes", "Cut Selected Keyframes"));
    setActionIcon(copySelectedKeyframesAct, QStringLiteral("timeline_keyframe_copy"));
    setActionIcon(cutSelectedKeyframesAct, QStringLiteral("timeline_keyframe_remove"));
  }
  if (ClipboardManager::instance().hasKeyframeData()) {
    pasteKeyframesAct =
        menu.addAction(tt("timeline.paste_keyframes_at_playhead", "Paste Keyframes at Playhead"));
    setActionIcon(pasteKeyframesAct, QStringLiteral("timeline_keyframe_paste"));
  }
  QAction *deleteSelectedKeyframesAct = nullptr;
  if (hasKeyframeTarget) {
    menu.addSeparator();
    deleteSelectedKeyframesAct =
        menu.addAction(tt("timeline.delete_selected_keyframes", "Delete Selected Keyframes"));
    setActionIcon(deleteSelectedKeyframesAct, QStringLiteral("timeline_keyframe_remove"));
  }
  QAction *cleanSelectedKeyframesAct = nullptr;
  if (!cleanTargetRefs.isEmpty()) {
    cleanSelectedKeyframesAct =
        menu.addAction(tt("timeline.keyframe_clean", "Keyframe Clean"));
    setActionIcon(cleanSelectedKeyframesAct, QStringLiteral("timeline_keyframe_clean"));
  }
  QAction *staggerStartAct = nullptr;
  QAction *staggerEndAct = nullptr;
  QAction *cascadeClipsAct = nullptr;
  QAction *overlapClipsAct = nullptr;
  QAction *reverseOrderStaggerAct = nullptr;
  QAction *randomStaggerAct = nullptr;
  if (clipUnderCursor) {
    QMenu *staggerMenu = menu.addMenu(tt("timeline.clip_stagger", "Clip Stagger"));
    staggerStartAct = staggerMenu->addAction(tt("timeline.stagger_start_4f", "Stagger Start +4f"));
    staggerEndAct = staggerMenu->addAction(tt("timeline.stagger_end_4f", "Stagger End +4f"));
    cascadeClipsAct = staggerMenu->addAction(tt("timeline.cascade_clips", "Cascade Clips"));
    overlapClipsAct = staggerMenu->addAction(tt("timeline.overlap_by_4_frames", "Overlap by 4 Frames"));
    reverseOrderStaggerAct = staggerMenu->addAction(tt("timeline.reverse_order_stagger", "Reverse Order Stagger"));
    randomStaggerAct = staggerMenu->addAction(tt("timeline.random_stagger", "Random Stagger"));
  }
  QAction *interpLinearAct = nullptr;
  QAction *interpEaseInAct = nullptr;
  QAction *interpEaseOutAct = nullptr;
  QAction *interpEaseInOutAct = nullptr;
  QAction *interpHoldAct = nullptr;
  QAction *interpBezierAct = nullptr;
  QAction *interpCatmullRomAct = nullptr;
  QAction *interpHermiteAct = nullptr;
  QMenu *interpolationMenu = nullptr;
  if (!interpolationTargets.isEmpty()) {
    menu.addSeparator();
    interpolationMenu = menu.addMenu(tt("timeline.interpolation", "Interpolation"));
    setMenuIcon(interpolationMenu, QStringLiteral("timeline_keyframe_interpolation"));
    interpLinearAct = interpolationMenu->addAction(tt("timeline.linear", "Linear"));
    interpEaseInAct = interpolationMenu->addAction(tt("timeline.ease_in", "Ease In"));
    interpEaseOutAct = interpolationMenu->addAction(tt("timeline.ease_out", "Ease Out"));
    interpEaseInOutAct = interpolationMenu->addAction(tt("timeline.ease_in_out", "Ease In/Out"));
    interpHoldAct = interpolationMenu->addAction(tt("timeline.hold", "Hold"));
    interpBezierAct = interpolationMenu->addAction(tt("timeline.bezier", "Bezier"));
    interpCatmullRomAct = interpolationMenu->addAction(tt("timeline.catmull_rom", "Catmull-Rom"));
    interpHermiteAct = interpolationMenu->addAction(tt("timeline.hermite", "Hermite"));
    setActionIcon(interpLinearAct, QStringLiteral("timeline_keyframe_interpolation"));
    setActionIcon(interpEaseInAct, QStringLiteral("timeline_keyframe_interpolation"));
    setActionIcon(interpEaseOutAct, QStringLiteral("timeline_keyframe_interpolation"));
    setActionIcon(interpEaseInOutAct, QStringLiteral("timeline_keyframe_interpolation"));
    setActionIcon(interpHoldAct, QStringLiteral("timeline_keyframe_anchor"));
    setActionIcon(interpBezierAct, QStringLiteral("timeline_keyframe_interpolation"));
    setActionIcon(interpCatmullRomAct, QStringLiteral("timeline_keyframe_interpolation"));
    setActionIcon(interpHermiteAct, QStringLiteral("timeline_keyframe_interpolation"));
  }
  QAction *breakTangentsAct = nullptr;
  QAction *unifyTangentsAct = nullptr;
  if (!interpolationTargets.isEmpty()) {
    interpolationMenu->addSeparator();
    breakTangentsAct = interpolationMenu->addAction(
        tt("timeline.break_tangents", "Break Tangents"));
    unifyTangentsAct = interpolationMenu->addAction(
        tt("timeline.unify_tangents", "Unify Tangents"));
    setActionIcon(breakTangentsAct, QStringLiteral("timeline_keyframe_interpolation"));
    setActionIcon(unifyTangentsAct, QStringLiteral("timeline_keyframe_interpolation"));
  }
  QAction *rovingOnAct = nullptr;
  QAction *markSoftAct = nullptr;
  QAction *confirmSoftAct = nullptr;
  QAction *discardSoftAct = nullptr;
  if (!selectedMarkers.isEmpty()) {
    QMenu* softMenu = menu.addMenu(tt("timeline.soft_keys", "Soft Keys"));
    setMenuIcon(softMenu, QStringLiteral("timeline_keyframe_select"));
    markSoftAct = softMenu->addAction(tt("timeline.mark_soft_keys", "Mark Selected as Soft"));
    confirmSoftAct = softMenu->addAction(tt("timeline.confirm_soft_keys", "Confirm Selected Soft Keys"));
    discardSoftAct = softMenu->addAction(tt("timeline.discard_soft_keys", "Discard Selected Soft Keys"));
    const bool anySoft = std::any_of(selectedMarkers.cbegin(), selectedMarkers.cend(),
        [](const auto& marker) { return marker.soft; });
    const bool anyFinal = std::any_of(selectedMarkers.cbegin(), selectedMarkers.cend(),
        [](const auto& marker) { return !marker.soft; });
    markSoftAct->setEnabled(anyFinal);
    confirmSoftAct->setEnabled(anySoft);
    discardSoftAct->setEnabled(anySoft);
    setActionIcon(markSoftAct, QStringLiteral("timeline_keyframe_select"));
    setActionIcon(confirmSoftAct, QStringLiteral("timeline_keyframe_add"));
    setActionIcon(discardSoftAct, QStringLiteral("timeline_keyframe_remove"));
  }
  QAction *rovingOffAct = nullptr;
  QMenu *rovingMenu = nullptr;
  if (!interpolationTargets.isEmpty()) {
    rovingMenu = menu.addMenu(tt("timeline.roving", "Roving"));
    setMenuIcon(rovingMenu, QStringLiteral("timeline_keyframe_roving"));
    const bool anyRoving = std::any_of(interpolationTargets.cbegin(), interpolationTargets.cend(),
                                       [](const auto &marker) { return marker.roving; });
    const bool allRoving = std::all_of(interpolationTargets.cbegin(), interpolationTargets.cend(),
                                       [](const auto &marker) { return marker.roving; });
    rovingOnAct = rovingMenu->addAction(tt("timeline.mark_as_roving", "Mark as Roving"));
    rovingOffAct = rovingMenu->addAction(tt("timeline.clear_roving", "Clear Roving"));
    setActionIcon(rovingOnAct, QStringLiteral("timeline_keyframe_roving"));
    setActionIcon(rovingOffAct, QStringLiteral("timeline_keyframe_anchor"));
    rovingOnAct->setCheckable(true);
    rovingOffAct->setCheckable(true);
    rovingOnAct->setChecked(allRoving);
    rovingOffAct->setChecked(!anyRoving);
  }
  QAction *anchorAbsoluteAct = nullptr;
  QAction *anchorLockToInAct = nullptr;
  QAction *anchorLockToOutAct = nullptr;
  QAction *anchorStretchAct = nullptr;
  QAction *colorNoneAct = nullptr;
  QAction *colorRedAct = nullptr;
  QAction *colorBlueAct = nullptr;
  QAction *colorYellowAct = nullptr;
  QAction *colorGreenAct = nullptr;
  QAction *colorPurpleAct = nullptr;
  QAction *colorGrayAct = nullptr;
  if (!selectedMarkers.isEmpty()) {
    QMenu *anchorMenu = menu.addMenu(tt("timeline.keyframe_time_constraint", "Keyframe Time Constraint"));
    setMenuIcon(anchorMenu, QStringLiteral("timeline_keyframe_anchor"));
    anchorAbsoluteAct = anchorMenu->addAction(tt("timeline.absolute", "Absolute"));
    anchorLockToInAct = anchorMenu->addAction(tt("timeline.pin_to_layer_time", "Pin to Layer Time"));
    anchorLockToOutAct = anchorMenu->addAction(tt("timeline.lock_to_out_point", "Lock to Out Point"));
    anchorStretchAct = anchorMenu->addAction(tt("timeline.stretch_with_layer", "Stretch with Layer"));
    setActionIcon(anchorAbsoluteAct, QStringLiteral("timeline_keyframe_anchor"));
    setActionIcon(anchorLockToInAct, QStringLiteral("timemenu_in_point"));
    setActionIcon(anchorLockToOutAct, QStringLiteral("timemenu_out_point"));
    setActionIcon(anchorStretchAct, QStringLiteral("timeline_keyframe_roving"));
  }
  if (!selectedMarkers.isEmpty()) {
    QMenu *colorMenu = menu.addMenu(tt("timeline.keyframe_color_label", "Keyframe Color Label"));
    setMenuIcon(colorMenu, QStringLiteral("timeline_keyframe_color"));
    colorNoneAct = colorMenu->addAction(tt("timeline.none", "None"));
    colorRedAct = colorMenu->addAction(tt("timeline.red", "Red"));
    colorBlueAct = colorMenu->addAction(tt("timeline.blue", "Blue"));
    colorYellowAct = colorMenu->addAction(tt("timeline.yellow", "Yellow"));
    colorGreenAct = colorMenu->addAction(tt("timeline.green", "Green"));
    colorPurpleAct = colorMenu->addAction(tt("timeline.purple", "Purple"));
    colorGrayAct = colorMenu->addAction(tt("timeline.gray", "Gray"));
    setActionIcon(colorNoneAct, QStringLiteral("timeline_keyframe_color"));
    setActionIcon(colorRedAct, QStringLiteral("timeline_keyframe_color"));
    setActionIcon(colorBlueAct, QStringLiteral("timeline_keyframe_color"));
    setActionIcon(colorYellowAct, QStringLiteral("timeline_keyframe_color"));
    setActionIcon(colorGreenAct, QStringLiteral("timeline_keyframe_color"));
    setActionIcon(colorPurpleAct, QStringLiteral("timeline_keyframe_color"));
    setActionIcon(colorGrayAct, QStringLiteral("timeline_keyframe_color"));
  }
  QAction *addMarkerFrameAct = nullptr;
  QAction *removeMarkerFrameAct = nullptr;
  if (markerUnderCursor && canEditFocusedProperty) {
    menu.addSeparator();
    addMarkerFrameAct =
        menu.addAction(tt("timeline.add_keyframe_at_marker_frame", "Add Keyframe at Marker Frame"));
    removeMarkerFrameAct =
        menu.addAction(tt("timeline.remove_keyframe_at_marker_frame", "Remove Keyframe at Marker Frame"));
    setActionIcon(addMarkerFrameAct, QStringLiteral("timeline_keyframe_add"));
    setActionIcon(removeMarkerFrameAct, QStringLiteral("timeline_keyframe_remove"));
  }

  QAction *splitClipAct = nullptr;
  QAction *duplicateClipAct = nullptr;
  QAction *renameClipAct = nullptr;
  QAction *trimInClipAct = nullptr;
  QAction *trimOutClipAct = nullptr;
  QAction *rippleTrimOutClipAct = nullptr;
  QAction *rippleTrimInClipAct = nullptr;
  QAction *rippleDeleteClipAct = nullptr;
  QAction *moveStartClipAct = nullptr;
  QAction *moveSelectedToPlayheadAct = nullptr;
  QAction *fitSelectedToWorkAreaAct = nullptr;
  QAction *setWorkAreaToSelectedAct = nullptr;
  QAction *editBlendModeAct = nullptr;
  QAction *editOpacityAct = nullptr;
  QAction *editAudioFadesAct = nullptr;
  QAction *editAudioGainAct = nullptr;
  QAction *editAudioPanAct = nullptr;
  QAction *editAudioPlaybackRateAct = nullptr;
  QAction *toggleAudioReverseAct = nullptr;
  QAction *editVideoAudioVolumeAct = nullptr;
  QAction *editVideoAudioPanAct = nullptr;
  QAction *editVideoPlaybackSpeedAct = nullptr;
  QAction *toggleVideoLoopAct = nullptr;
  QAction *toggleAudioMuteAct = nullptr;
  QAction *localizeSourceAct = nullptr;
  QAction *relinkSharedSourceAct = nullptr;
  QAction *relinkSourceAct = nullptr;
  QAction *revealSourceFolderAct = nullptr;
  QAction *revealProxyFolderAct = nullptr;
  QAction *editImageSequenceFrameRateAct = nullptr;
  QAction *editImageTransferFunctionAct = nullptr;
  QAction *toggleImageFitToLayerAct = nullptr;
  QAction *editImageColorSpaceAct = nullptr;
  QAction *deleteClipAct = nullptr;
  if (clipUnderCursor) {
    if (!markerUnderCursor) {
      menu.addSeparator();
    }
    splitClipAct = menu.addAction(tt("timeline.split_layer_at_playhead", "Split Layer at Playhead"));
    duplicateClipAct = menu.addAction(tt("timeline.duplicate_layer", "Duplicate Layer"));
    renameClipAct = menu.addAction(tt("timeline.rename_layer", "Rename Layer..."));
    moveStartClipAct = menu.addAction(tt("timeline.move_start_to_playhead", "Move Start to Playhead"));
    trimInClipAct = menu.addAction(tt("timeline.trim_in_at_playhead", "Trim In at Playhead"));
    trimOutClipAct = menu.addAction(tt("timeline.trim_out_at_playhead", "Trim Out at Playhead"));
    rippleTrimOutClipAct =
        menu.addAction(tt("timeline.ripple_trim_out_at_playhead", "Ripple Trim Out at Playhead"));
    rippleTrimInClipAct =
        menu.addAction(tt("timeline.ripple_trim_in_at_playhead", "Ripple Trim In at Playhead"));
    rippleDeleteClipAct =
        menu.addAction(tt("timeline.ripple_delete_close_gap", "Ripple Delete (Close Gap)"));
    QMenu *rangeMenu = menu.addMenu(tt("timeline.selection_range", "Selection Range"));
    moveSelectedToPlayheadAct =
        rangeMenu->addAction(tt("timeline.move_selected_to_playhead", "Move Selected to Playhead"));
    fitSelectedToWorkAreaAct =
        rangeMenu->addAction(tt("timeline.fit_selected_to_work_area", "Fit Selected to Work Area"));
    setWorkAreaToSelectedAct =
        rangeMenu->addAction(tt("timeline.set_work_area_to_selected", "Set Work Area to Selected"));
    if (composition) {
      const auto &clip = impl_->clips_[clipHit.clipIndex];
      const auto clipLayer = composition->layerById(clip.layerId);
      QString sourcePath;
      bool supportsSourceRelink = false;
      bool hasProxy = false;
      if (const auto audioLayer =
              ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(clipLayer)) {
        sourcePath = audioLayer->sourcePath().trimmed();
        supportsSourceRelink = true;
      } else if (const auto imageLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(clipLayer)) {
        sourcePath = imageLayer->sourcePath().trimmed();
        supportsSourceRelink = true;
      } else if (const auto videoLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(clipLayer)) {
        sourcePath = videoLayer->sourcePath().trimmed();
        supportsSourceRelink = true;
        hasProxy = videoLayer->hasProxy() &&
                   !videoLayer->proxyPath().trimmed().isEmpty();
      }
      if (supportsSourceRelink) {
        QMenu *mediaMenu = menu.addMenu(tt("timeline.media", "Media"));
        relinkSourceAct = mediaMenu->addAction(
            tt("timeline.relink_source", "Relink Source..."));
        if (!sourcePath.isEmpty()) {
          revealSourceFolderAct = mediaMenu->addAction(
              tt("timeline.reveal_source_folder", "Reveal Source Folder"));
        }
        if (hasProxy) {
          revealProxyFolderAct = mediaMenu->addAction(
              tt("timeline.reveal_proxy_folder", "Reveal Proxy Folder"));
        }
      }
      if (ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(clipLayer)) {
        QMenu *audioMenu = menu.addMenu(tt("timeline.audio", "Audio"));
        editAudioFadesAct = audioMenu->addAction(
            tt("timeline.edit_audio_fades", "Set Audio Fades..."));
        const auto audioLayer =
            ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(clipLayer);
        toggleAudioMuteAct = audioMenu->addAction(
            audioLayer->isMuted() ? tt("timeline.unmute_audio", "Unmute Audio")
                                  : tt("timeline.mute_audio", "Mute Audio"));
      } else if (const auto videoLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(clipLayer)) {
        QMenu *videoMenu = menu.addMenu(tt("timeline.video", "Video"));
        toggleAudioMuteAct = videoMenu->addAction(
            videoLayer->isAudioMuted()
                ? tt("timeline.unmute_audio", "Unmute Audio")
                : tt("timeline.mute_audio", "Mute Audio"));
      }
    }
    deleteClipAct = menu.addAction(tt("timeline.delete_layer", "Delete Layer"));
  }

  const QAction *chosen = menu.exec(
      accessibilityMenuPosition(menu, event->globalPos()));
  if (!chosen) {
    event->accept();
    return;
  }

  if (areaUnderCursor &&
      (chosen == selectAreaAct || chosen == deleteAreaPointsAct ||
       chosen == setAreaValueAct)) {
    const auto &area = keyframeAreas[areaHit.areaIndex];
    const QSet<QString> areaSelection = keyframeSelectionSetForArea(area);
    setSelectedKeyframeKeys(areaSelection);
    setKeyframeContext(area.layerId, area.propertyPath);
    clipSelected(QString(), area.layerId);
    if (chosen == setAreaValueAct) {
      bool numericArea = false;
      double currentValue = area.value.toDouble(&numericArea);
      const bool scalePercent = isPercentScalePropertyPath(area.propertyPath);
      if (numericArea && scalePercent) {
        currentValue *= 100.0;
      }
      if (numericArea && composition) {
        bool accepted = false;
        const double nextValue = QInputDialog::getDouble(
            this, tt("timeline.set_area_value_title", "Set Area Value"),
            scalePercent ? tt("timeline.area_value_prompt_percent", "Value (%)")
                         : tt("timeline.area_value_prompt", "Value"),
            currentValue, -1000000.0,
            1000000.0, 3, &accepted);
        if (accepted) {
          const double storedValue =
              scalePercent ? nextValue / 100.0 : nextValue;
          QVector<KeyframePropertySnapshot> beforeSnapshots;
          QVector<KeyframePropertySnapshot> afterSnapshots;
          if (applyValueToKeyframeArea(composition, area, QVariant(storedValue),
                                       &beforeSnapshots, &afterSnapshots)) {
            if (auto *mgr = UndoManager::instance()) {
              QPointer<ArtifactTimelineTrackPainterView> self(this);
              const auto trackRows = impl_->trackRows_;
                  if (!pushTimelineKeyframeSnapshotWithRollback(
                      mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
                  QStringLiteral("Set Keyframe Area Value"),
                  TimelineKeyframeSnapshotCommand::Operation{
                  [self, composition, afterSnapshots, areaSelection, trackRows]() {
                    const bool applied =
                        applyKeyframePropertySnapshots(composition, afterSnapshots);
                    if (!self) {
                      return applied;
                    }
                    ArtifactLayerSelectionManager *selectionManager = nullptr;
                    if (auto *app = ArtifactApplicationManager::instance()) {
                      selectionManager = app->layerSelectionManager();
                    }
                    self->syncSelectionState(composition, selectionManager, trackRows,
                                             true);
                    self->setSelectedKeyframeKeys(areaSelection);
                    return applied;
                  }},
                  TimelineKeyframeSnapshotCommand::Operation{
                  [self, composition, beforeSnapshots, areaSelection, trackRows]() {
                    const bool applied =
                        applyKeyframePropertySnapshots(composition, beforeSnapshots);
                    if (!self) {
                      return applied;
                    }
                    ArtifactLayerSelectionManager *selectionManager = nullptr;
                    if (auto *app = ArtifactApplicationManager::instance()) {
                      selectionManager = app->layerSelectionManager();
                    }
                    self->syncSelectionState(composition, selectionManager, trackRows,
                                             true);
                    self->setSelectedKeyframeKeys(areaSelection);
                    return applied;
                  }}), composition, beforeSnapshots)) {
                setSelectedKeyframeKeys(impl_->selectedMarkerKeys_);
                event->accept();
                return;
              }
            }
            ArtifactLayerSelectionManager *selectionManager = nullptr;
            if (auto *app = ArtifactApplicationManager::instance()) {
              selectionManager = app->layerSelectionManager();
            }
            syncSelectionState(composition, selectionManager, impl_->trackRows_, true);
            setSelectedKeyframeKeys(areaSelection);
            timelineDebugMessage(
                QStringLiteral("Set keyframe area value to %1")
                    .arg(QString::number(nextValue, 'f', 3)));
          }
        }
      }
    }
    if (chosen == deleteAreaPointsAct) {
      deleteSelectedKeyframeMarkers();
    }
    event->accept();
    return;
  }

  if (chosen == addLayerMarkerAct) {
    if (auto *service = ArtifactPlaybackService::instance()) {
      service->addLayerMarkerAt(targetLayerId, FramePosition(contextFrame),
                                QString());
    }
    event->accept();
    return;
  }

  if (chosen == jumpToMarkerAct) {
    const double targetFrame = std::clamp(static_cast<double>(contextFrame), 0.0,
                                          std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)));
    setCurrentFrame(targetFrame);
    ArtifactCore::globalEventBus().publish<TimelineSeekRequestedEvent>(
        TimelineSeekRequestedEvent{targetFrame});
    event->accept();
    return;
  }

  if (interpolationMenu &&
      (chosen == interpLinearAct || chosen == interpEaseInAct ||
       chosen == interpEaseOutAct || chosen == interpEaseInOutAct ||
       chosen == interpHoldAct || chosen == interpBezierAct ||
       chosen == interpCatmullRomAct || chosen == interpHermiteAct)) {
    const ArtifactCore::InterpolationType type =
        (chosen == interpLinearAct)   ? ArtifactCore::InterpolationType::Linear
        : (chosen == interpEaseInAct) ? ArtifactCore::InterpolationType::EaseIn
        : (chosen == interpEaseOutAct) ? ArtifactCore::InterpolationType::EaseOut
        : (chosen == interpEaseInOutAct)
            ? ArtifactCore::InterpolationType::EaseInOut
        : (chosen == interpHoldAct)   ? ArtifactCore::InterpolationType::Constant
        : (chosen == interpCatmullRomAct)
            ? ArtifactCore::InterpolationType::CatmullRom
        : (chosen == interpHermiteAct)
            ? ArtifactCore::InterpolationType::Hermite
                                        : ArtifactCore::InterpolationType::Bezier;

    ArtifactCompositionPtr currentComposition = composition;
    if (!currentComposition) {
      if (auto *svc = ArtifactProjectService::instance()) {
        currentComposition = svc->currentComposition().lock();
      }
    }
    int applied = 0;
    if (currentComposition) {
      applied = applyInterpolationToSelectedKeyframesImpl(
          currentComposition, interpolationTargets, type);
    }
    if (applied > 0) {
      const QString typeLabel =
          (type == ArtifactCore::InterpolationType::Linear)
              ? QStringLiteral("Linear")
              : (type == ArtifactCore::InterpolationType::EaseIn)
                    ? QStringLiteral("Ease In")
                    : (type == ArtifactCore::InterpolationType::EaseOut)
                          ? QStringLiteral("Ease Out")
                          : (type == ArtifactCore::InterpolationType::EaseInOut)
                                ? QStringLiteral("Ease In/Out")
                                : (type == ArtifactCore::InterpolationType::Constant)
                                      ? QStringLiteral("Hold")
                                      : (type == ArtifactCore::InterpolationType::CatmullRom)
                                            ? QStringLiteral("Catmull-Rom")
                                            : (type == ArtifactCore::InterpolationType::Hermite)
                                                  ? QStringLiteral("Hermite")
                                                  : QStringLiteral("Bezier");
      timelineDebugMessage(
          QStringLiteral("Applied %1 interpolation to %2 %3")
              .arg(typeLabel)
              .arg(applied)
              .arg(formatKeyframeNoun(applied)));
      update();
    }
    event->accept();
    return;
  }

  if (setSelectedKeyframeValueAct && chosen == setSelectedKeyframeValueAct) {
    promptSetSelectedKeyframeValue();
    event->accept();
    return;
  }

  if (breakTangentsAct && (chosen == breakTangentsAct || chosen == unifyTangentsAct)) {
    const bool breakMode = (chosen == breakTangentsAct);
    ArtifactCompositionPtr currentComposition = composition;
    if (!currentComposition) {
      if (auto *svc = ArtifactProjectService::instance()) {
        currentComposition = svc->currentComposition().lock();
      }
    }
    if (currentComposition) {
      const auto refs = collectPropertyRefsFromMarkers(interpolationTargets);
      const auto beforeSnapshots = captureKeyframePropertySnapshots(currentComposition, refs);
      QVector<KeyframePropertySnapshot> afterSnapshots = beforeSnapshots;
      const int64_t scale = timelineFrameRateScale(currentComposition);
      for (auto &snapshot : afterSnapshots) {
        const auto layer = currentComposition->layerById(snapshot.layerId);
        if (!layer) continue;
        const auto property = findLayerPropertyByPath(layer, snapshot.propertyPath);
        if (!property) continue;
        for (auto &keyframe : snapshot.keyframes) {
          const RationalTime keyTime = keyframe.time;
          if (property->hasKeyFrameAt(keyTime)) {
            if (breakMode) {
              keyframe.cp1_x = std::abs(keyframe.cp1_x) > 0
                                   ? keyframe.cp1_x
                                   : static_cast<int64_t>(
                                         std::llround(static_cast<double>(scale) * 0.167));
              keyframe.cp2_x = std::abs(keyframe.cp2_x) > 0
                                   ? keyframe.cp2_x
                                   : static_cast<int64_t>(
                                         std::llround(static_cast<double>(scale) * 0.167));
            } else {
              const int64_t mirrorFrame = std::max<int64_t>(0, keyframe.cp2_x);
              const float mirrorValue = keyframe.cp2_y;
              keyframe.cp1_x = -mirrorFrame;
              keyframe.cp1_y = -mirrorValue;
              keyframe.cp2_x = mirrorFrame;
              keyframe.cp2_y = mirrorValue;
            }
          }
        }
      }
      if (!applyKeyframePropertySnapshots(currentComposition, afterSnapshots)) {
        applyKeyframePropertySnapshots(currentComposition, beforeSnapshots);
        event->accept();
        return;
      }
      if (auto *mgr = UndoManager::instance()) {
        QPointer<ArtifactTimelineTrackPainterView> self(this);
        if (!pushTimelineKeyframeSnapshotWithRollback(
                mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
            breakMode ? QStringLiteral("Break Tangents") : QStringLiteral("Unify Tangents"),
            TimelineKeyframeSnapshotCommand::Operation{
            [self, currentComposition, afterSnapshots]() {
              const bool applied =
                  applyKeyframePropertySnapshots(currentComposition, afterSnapshots);
              if (self) {
                ArtifactLayerSelectionManager *sel = nullptr;
                if (auto *app = ArtifactApplicationManager::instance())
                  sel = app->layerSelectionManager();
                self->syncSelectionState(currentComposition, sel, self->impl_->trackRows_, true);
              }
              return applied;
            }},
            TimelineKeyframeSnapshotCommand::Operation{
            [self, currentComposition, beforeSnapshots]() {
              const bool applied =
                  applyKeyframePropertySnapshots(currentComposition, beforeSnapshots);
              if (self) {
                ArtifactLayerSelectionManager *sel = nullptr;
                if (auto *app = ArtifactApplicationManager::instance())
                  sel = app->layerSelectionManager();
                self->syncSelectionState(currentComposition, sel, self->impl_->trackRows_, true);
              }
              return applied;
            }}), currentComposition, beforeSnapshots)) {
          update();
          event->accept();
          return;
        }
      }
      timelineDebugMessage(
          breakMode ? QStringLiteral("Broke tangents on selected keyframes")
                    : QStringLiteral("Unified tangents on selected keyframes"));
      update();
    }
    event->accept();
    return;
  }

  if (markSoftAct && (chosen == markSoftAct || chosen == confirmSoftAct ||
                     chosen == discardSoftAct)) {
    editSoftKeyframes(selectedMarkers, chosen == markSoftAct,
                      chosen == discardSoftAct);
    event->accept();
    return;
  }
  if (addSoftKeyframeAct && chosen == addSoftKeyframeAct) {
    KeyframeMarkerVisual target;
    target.layerId = targetLayerId;
    target.propertyPath = targetPropertyPath;
    target.frame = static_cast<double>(contextFrame);
    QVector<KeyframeMarkerVisual> targets;
    targets.push_back(target);
    editSoftKeyframes(targets, true, false, true);
    event->accept();
    return;
  }

  if (rovingMenu && (chosen == rovingOnAct || chosen == rovingOffAct)) {
    ArtifactCompositionPtr currentComposition = composition;
    if (!currentComposition) {
      if (auto *svc = ArtifactProjectService::instance()) {
        currentComposition = svc->currentComposition().lock();
      }
    }
    const bool roving = chosen == rovingOnAct;
    int applied = 0;
    if (currentComposition) {
      applied = applyRovingToSelectedKeyframesImpl(currentComposition, interpolationTargets, roving);
    }
    if (applied > 0) {
      timelineDebugMessage(
          QStringLiteral("%1 roving on %2 %3")
              .arg(roving ? QStringLiteral("Enabled") : QStringLiteral("Disabled"))
              .arg(applied)
              .arg(formatKeyframeNoun(applied)));
      update();
    }
    event->accept();
    return;
  }

  if (anchorAbsoluteAct &&
      (chosen == anchorAbsoluteAct || chosen == anchorLockToInAct ||
       chosen == anchorLockToOutAct || chosen == anchorStretchAct)) {
    const auto anchor =
        (chosen == anchorAbsoluteAct)   ? ArtifactCore::KeyFrame::Anchor::Absolute
        : (chosen == anchorLockToInAct) ? ArtifactCore::KeyFrame::Anchor::LockToIn
        : (chosen == anchorLockToOutAct) ? ArtifactCore::KeyFrame::Anchor::LockToOut
                                        : ArtifactCore::KeyFrame::Anchor::StretchWithLayer;
    if (setSelectedKeyframeAnchor(anchor)) {
      event->accept();
      return;
    }
    event->accept();
    return;
  }

  if (colorNoneAct &&
      (chosen == colorNoneAct || chosen == colorRedAct ||
       chosen == colorBlueAct || chosen == colorYellowAct ||
       chosen == colorGreenAct || chosen == colorPurpleAct ||
       chosen == colorGrayAct)) {
    const auto label =
        (chosen == colorNoneAct)    ? ArtifactCore::KeyFrame::ColorLabel::None
        : (chosen == colorRedAct)   ? ArtifactCore::KeyFrame::ColorLabel::Red
        : (chosen == colorBlueAct)  ? ArtifactCore::KeyFrame::ColorLabel::Blue
        : (chosen == colorYellowAct) ? ArtifactCore::KeyFrame::ColorLabel::Yellow
        : (chosen == colorGreenAct)  ? ArtifactCore::KeyFrame::ColorLabel::Green
        : (chosen == colorPurpleAct) ? ArtifactCore::KeyFrame::ColorLabel::Purple
                                     : ArtifactCore::KeyFrame::ColorLabel::Gray;
    if (setSelectedKeyframeColorLabel(label)) {
      event->accept();
      return;
    }
    event->accept();
    return;
  }

  if (chosen == duplicateSelectedKeyframesAct) {
    if (duplicateSelectedKeyframeMarkersAtCurrentFrame()) {
      event->accept();
      return;
    }
    event->accept();
    return;
  }

  if (chosen == shrinkSelectedKeyframesAct || chosen == stretchSelectedKeyframesAct ||
      chosen == reverseSelectedKeyframesAct || chosen == reverseAllCurrentLayerKeyframesAct ||
      chosen == reverseAllSelectedLayersKeyframesAct || chosen == reverseAllCompositionKeyframesAct ||
      chosen == normalizeSelectedKeyframesAct ||
      chosen == moveSelectedKeyframesToPlayheadAct ||
      chosen == fitSelectedKeyframesToWorkAreaAct ||
      chosen == scaleSelectedKeyframesAct || chosen == offsetSelectedKeyframesAct) {
    if (chosen == reverseSelectedKeyframesAct) {
      reverseSelectedKeyframeMarkers();
      event->accept();
      return;
    }
    if (chosen == reverseAllCurrentLayerKeyframesAct) {
      reverseAllKeyframesInCurrentLayer();
      event->accept();
      return;
    }
    if (chosen == reverseAllSelectedLayersKeyframesAct) {
      reverseAllKeyframesInSelectedLayers();
      event->accept();
      return;
    }
    if (chosen == reverseAllCompositionKeyframesAct) {
      reverseAllKeyframesInComposition();
      event->accept();
      return;
    }
    ArtifactCompositionPtr currentComposition = composition;
    if (!currentComposition) {
      if (auto *svc = ArtifactProjectService::instance()) {
        currentComposition = svc->currentComposition().lock();
      }
    }
    if (currentComposition && !selectedMarkers.isEmpty()) {
      const auto refs = collectPropertyRefsFromMarkers(selectedMarkers);
      const auto beforeSnapshots =
          captureKeyframePropertySnapshots(currentComposition, refs);
      const QSet<QString> beforeSelectionKeys = impl_->selectedMarkerKeys_;
      KeyframeRangeTransformOptions options;
      if (chosen == shrinkSelectedKeyframesAct) {
        options.kind = KeyframeRangeTransformKind::Stretch;
        options.scale = 0.5;
      } else if (chosen == stretchSelectedKeyframesAct) {
        options.kind = KeyframeRangeTransformKind::Stretch;
        options.scale = 2.0;
      } else if (chosen == normalizeSelectedKeyframesAct) {
        options.kind = KeyframeRangeTransformKind::Normalize;
        options.targetDuration = std::max<qint64>(1, contextFrame + 1);
      } else if (chosen == moveSelectedKeyframesToPlayheadAct) {
        options.kind = KeyframeRangeTransformKind::Stretch;
        options.scale = 1.0;
        options.useTargetStartFrame = true;
        options.targetStartFrame = static_cast<qint64>(std::llround(
            std::clamp(impl_->currentFrame_, 0.0,
                       std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)))));
      } else if (chosen == fitSelectedKeyframesToWorkAreaAct) {
        const ArtifactCore::FrameRange workArea = currentComposition->workAreaRange();
        options.kind = KeyframeRangeTransformKind::Normalize;
        options.targetDuration = std::max<qint64>(1, workArea.end() - workArea.start());
        options.useTargetStartFrame = true;
        options.targetStartFrame = std::max<qint64>(0, workArea.start());
      } else if (chosen == scaleSelectedKeyframesAct) {
        options.kind = KeyframeRangeTransformKind::ScaleValues;
        options.valueScale = 1.25;
      } else if (chosen == offsetSelectedKeyframesAct) {
        options.kind = KeyframeRangeTransformKind::OffsetValues;
        options.valueOffset = 5.0;
      }

      QSet<QString> nextSelectionKeys;
      int affectedCount = 0;
      const bool changed = applySelectedKeyframeRangeTransform(
          currentComposition, selectedMarkers, options, &nextSelectionKeys,
          &affectedCount);
      if (changed) {
        const auto afterSnapshots =
            captureKeyframePropertySnapshots(currentComposition, refs);
        if (auto *mgr = UndoManager::instance()) {
          QPointer<ArtifactTimelineTrackPainterView> self(this);
          const QSet<QString> afterSelectionKeys = nextSelectionKeys;
          if (!pushTimelineKeyframeSnapshotWithRollback(
                  mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
              QStringLiteral("Transform Selected Keyframes"),
              TimelineKeyframeSnapshotCommand::Operation{
              [self, currentComposition, afterSnapshots, afterSelectionKeys]() {
                const bool applied =
                    applyKeyframePropertySnapshots(currentComposition, afterSnapshots);
                if (!self) {
                  return applied;
                }
                ArtifactLayerSelectionManager *selectionManager = nullptr;
                if (auto *app = ArtifactApplicationManager::instance()) {
                  selectionManager = app->layerSelectionManager();
                }
                self->syncSelectionState(currentComposition, selectionManager,
                                         self->impl_->trackRows_, true);
                self->setSelectedKeyframeKeys(afterSelectionKeys);
                return applied;
              }},
              TimelineKeyframeSnapshotCommand::Operation{
              [self, currentComposition, beforeSnapshots, beforeSelectionKeys]() {
                const bool applied =
                    applyKeyframePropertySnapshots(currentComposition, beforeSnapshots);
                if (!self) {
                  return applied;
                }
                ArtifactLayerSelectionManager *selectionManager = nullptr;
                if (auto *app = ArtifactApplicationManager::instance()) {
                  selectionManager = app->layerSelectionManager();
                }
                self->syncSelectionState(currentComposition, selectionManager,
                                         self->impl_->trackRows_, true);
                self->setSelectedKeyframeKeys(beforeSelectionKeys);
                return applied;
              }}), currentComposition, beforeSnapshots)) {
            setSelectedKeyframeKeys(beforeSelectionKeys);
            event->accept();
            return;
          }
        }
        impl_->selectedMarkerKeys_ = std::move(nextSelectionKeys);
        ArtifactLayerSelectionManager *selectionManager = nullptr;
        if (auto *app = ArtifactApplicationManager::instance()) {
          selectionManager = app->layerSelectionManager();
        }
        syncSelectionState(currentComposition, selectionManager, impl_->trackRows_, true);
        timelineDebugMessage(
            QStringLiteral("Transformed %1 %2")
                .arg(affectedCount)
                .arg(formatKeyframeNoun(affectedCount)));
        update();
      }
    }
    event->accept();
    return;
  }

  if (chosen == selectSamePropertyKeyframesAct) {
    selectSamePropertyKeyframeMarkers();
    event->accept();
    return;
  }

  if (chosen == selectNeighborKeyframesAct) {
    selectNeighborKeyframeMarkers();
    event->accept();
    return;
  }

  if (chosen == distributeSelectedKeyframesAct) {
    if (distributeSelectedKeyframeMarkersEvenly()) {
      event->accept();
      return;
    }
    event->accept();
    return;
  }

  if (chosen == repeatSelectedKeyframesAct) {
    if (repeatSelectedKeyframeMarkersAtCurrentFrame()) {
      event->accept();
      return;
    }
    event->accept();
    return;
  }

  if (chosen == keyPatternDialogAct) {
    QWidget *cursor = parentWidget();
    while (cursor) {
      if (auto *button = cursor->findChild<QToolButton *>(
              QStringLiteral("timelineKeyPatternButton"),
              Qt::FindChildrenRecursively)) {
        button->click();
        break;
      }
      cursor = cursor->parentWidget();
    }
    event->accept();
    return;
  }

  if (chosen == copySelectedKeyframesAct) {
    if (triggerTimelineShortcut(this, Qt::Key_C, Qt::ControlModifier)) {
      event->accept();
      return;
    }
    event->accept();
    return;
  }

  if (chosen == cutSelectedKeyframesAct) {
    if (triggerTimelineShortcut(this, Qt::Key_C, Qt::ControlModifier) &&
        deleteSelectedKeyframeMarkers()) {
      event->accept();
      return;
    }
    event->accept();
    return;
  }

  if (chosen == pasteKeyframesAct) {
    if (triggerTimelineShortcut(this, Qt::Key_V, Qt::ControlModifier)) {
      event->accept();
      return;
    }
    event->accept();
    return;
  }

  if (chosen == deleteSelectedKeyframesAct) {
    if (deleteSelectedKeyframeMarkers()) {
      event->accept();
      return;
    }
    event->accept();
    return;
  }

  if (chosen == staggerStartAct || chosen == staggerEndAct ||
      chosen == cascadeClipsAct || chosen == overlapClipsAct ||
      chosen == reverseOrderStaggerAct || chosen == randomStaggerAct) {
    auto *svc = ArtifactProjectService::instance();
    auto currentComp = svc ? svc->currentComposition().lock() : nullptr;
    auto *selManager = ArtifactApplicationManager::instance()
                           ? ArtifactApplicationManager::instance()->layerSelectionManager()
                           : nullptr;
    if (!currentComp || !selManager) {
      event->accept();
      return;
    }
    const auto selectedLayers = selManager->selectedLayers();
    if (selectedLayers.isEmpty()) {
      event->accept();
      return;
    }
    QVector<ArtifactAbstractLayerPtr> orderedLayers = selectedLayers.values().toVector();
    std::sort(orderedLayers.begin(), orderedLayers.end(),
              [](const auto &lhs, const auto &rhs) {
                if (!lhs || !rhs) {
                  return lhs && !rhs;
                }
                const qint64 lhsIn = lhs->inPoint().framePosition();
                const qint64 rhsIn = rhs->inPoint().framePosition();
                if (lhsIn != rhsIn) {
                  return lhsIn < rhsIn;
                }
                return lhs->id().toString() < rhs->id().toString();
              });
    if (chosen == reverseOrderStaggerAct) {
      std::reverse(orderedLayers.begin(), orderedLayers.end());
    } else if (chosen == randomStaggerAct) {
      std::shuffle(orderedLayers.begin(), orderedLayers.end(),
                   std::mt19937{static_cast<unsigned>(
                       std::max<qint64>(1, contextFrame + 1))});
    }
    const qint64 step = 4;
    qint64 cursor = contextFrame;
    for (const auto &layer : orderedLayers) {
      if (!layer) {
        continue;
      }
      if (chosen == staggerStartAct) {
        moveTimelineLayer(currentComp->id(), layer->id().toString(),
                          cursor, 0.0);
        cursor += step;
      } else if (chosen == staggerEndAct) {
        const qint64 duration = layer->outPoint().framePosition() -
                                layer->inPoint().framePosition();
        moveTimelineLayer(currentComp->id(), layer->id().toString(),
                          std::max<qint64>(0, cursor - duration), 0.0);
        cursor += step;
      } else if (chosen == cascadeClipsAct) {
        moveTimelineLayer(currentComp->id(), layer->id().toString(),
                          cursor, 0.0);
        cursor = layer->outPoint().framePosition();
      } else if (chosen == overlapClipsAct) {
        moveTimelineLayer(currentComp->id(), layer->id().toString(),
                          cursor, 0.0);
        cursor += std::max<qint64>(1, layer->outPoint().framePosition() -
                                        layer->inPoint().framePosition() - step);
      }
    }
    timelineDebugMessage(QStringLiteral("Applied clip stagger"));
    event->accept();
    return;
  }

  if (chosen == cleanSelectedKeyframesAct) {
    ArtifactCompositionPtr currentComposition = composition;
    if (!currentComposition) {
      if (auto *svc = ArtifactProjectService::instance()) {
        currentComposition = svc->currentComposition().lock();
      }
    }
    if (currentComposition && !cleanTargetRefs.isEmpty()) {
      const auto beforeSnapshots =
          captureKeyframePropertySnapshots(currentComposition, cleanTargetRefs);
      int removedCount = 0;
      const bool changed = cleanNearDuplicateKeyframes(currentComposition,
                                                       cleanTargetRefs,
                                                       &removedCount);
      if (changed) {
        const auto afterSnapshots =
            captureKeyframePropertySnapshots(currentComposition, cleanTargetRefs);
        if (auto *mgr = UndoManager::instance()) {
          QPointer<ArtifactTimelineTrackPainterView> self(this);
          if (!pushTimelineKeyframeSnapshotWithRollback(
                  mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
              QStringLiteral("Clean Keyframes"),
              TimelineKeyframeSnapshotCommand::Operation{
              [self, currentComposition, afterSnapshots]() {
                const bool applied =
                    applyKeyframePropertySnapshots(currentComposition,
                                                   afterSnapshots);
                if (!self) {
                  return applied;
                }
                ArtifactLayerSelectionManager *selectionManager = nullptr;
                if (auto *app = ArtifactApplicationManager::instance()) {
                  selectionManager = app->layerSelectionManager();
                }
                self->syncSelectionState(currentComposition, selectionManager,
                                         self->impl_->trackRows_, true);
                return applied;
              }},
              TimelineKeyframeSnapshotCommand::Operation{
              [self, currentComposition, beforeSnapshots]() {
                const bool applied =
                    applyKeyframePropertySnapshots(currentComposition,
                                                   beforeSnapshots);
                if (!self) {
                  return applied;
                }
                ArtifactLayerSelectionManager *selectionManager = nullptr;
                if (auto *app = ArtifactApplicationManager::instance()) {
                  selectionManager = app->layerSelectionManager();
                }
                self->syncSelectionState(currentComposition, selectionManager,
                                         self->impl_->trackRows_, true);
                return applied;
              }}), currentComposition, beforeSnapshots)) {
            event->accept();
            return;
          }
        }

        ArtifactLayerSelectionManager *selectionManager = nullptr;
        if (auto *app = ArtifactApplicationManager::instance()) {
          selectionManager = app->layerSelectionManager();
        }
        syncSelectionState(currentComposition, selectionManager, impl_->trackRows_,
                           true);
        timelineDebugMessage(
            QStringLiteral("Cleaned %1 %2")
                .arg(removedCount)
                .arg(formatKeyframeNoun(removedCount)));
        update();
        event->accept();
        return;
      }
    }
    event->accept();
    return;
  }

  if ((chosen == moveSelectedToPlayheadAct || chosen == fitSelectedToWorkAreaAct ||
       chosen == setWorkAreaToSelectedAct) &&
      composition) {
    auto *selManager = ArtifactApplicationManager::instance()
                           ? ArtifactApplicationManager::instance()->layerSelectionManager()
                           : nullptr;
    const auto selectedLayers = selManager ? selManager->selectedLayers()
                                           : QSet<ArtifactAbstractLayerPtr>{};
    QVector<ArtifactAbstractLayerPtr> orderedLayers = selectedLayers.values().toVector();
    std::sort(orderedLayers.begin(), orderedLayers.end(),
              [](const auto &lhs, const auto &rhs) {
                if (!lhs || !rhs) {
                  return lhs && !rhs;
                }
                const qint64 lhsIn = lhs->inPoint().framePosition();
                const qint64 rhsIn = rhs->inPoint().framePosition();
                if (lhsIn != rhsIn) {
                  return lhsIn < rhsIn;
                }
                return lhs->id().toString() < rhs->id().toString();
              });

    if (orderedLayers.isEmpty() && clipUnderCursor) {
      const auto &clip = impl_->clips_[clipHit.clipIndex];
      if (auto layer = composition->layerById(clip.layerId)) {
        orderedLayers.push_back(layer);
      }
    }

    bool changed = false;
    const qint64 currentFrame = static_cast<qint64>(std::llround(
        std::clamp(impl_->currentFrame_, 0.0,
                   std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)))));

    if (chosen == moveSelectedToPlayheadAct) {
      for (const auto &layer : orderedLayers) {
        if (!layer || layer->isLocked()) {
          continue;
        }
        changed |= applyTimelineLayerRangeEdit(layer, currentFrame, 0, true);
      }
    } else if (chosen == fitSelectedToWorkAreaAct) {
      const ArtifactCore::FrameRange workArea = composition->workAreaRange();
      const qint64 workStart = std::max<qint64>(0, workArea.start());
      const qint64 workDuration = std::max<qint64>(1, workArea.end() - workStart);
      for (const auto &layer : orderedLayers) {
        if (!layer || layer->isLocked()) {
          continue;
        }
        changed |= applyTimelineLayerRangeEdit(layer, workStart, workDuration, false);
      }
    } else if (chosen == setWorkAreaToSelectedAct && !orderedLayers.isEmpty()) {
      qint64 minIn = std::numeric_limits<qint64>::max();
      qint64 maxOut = 0;
      for (const auto &layer : orderedLayers) {
        if (!layer) {
          continue;
        }
        minIn = std::min(minIn, layer->inPoint().framePosition());
        maxOut = std::max(maxOut, layer->outPoint().framePosition());
      }
      if (minIn != std::numeric_limits<qint64>::max() && maxOut > minIn) {
        if (auto *playback = ArtifactPlaybackService::instance()) {
          changed = playback->setWorkAreaRange(
              composition, ArtifactCore::FrameRange(minIn, maxOut));
        } else {
          composition->setWorkAreaRange(ArtifactCore::FrameRange(minIn, maxOut));
          changed = true;
        }
      }
    }

    if (changed) {
      const QString actionText =
          chosen == moveSelectedToPlayheadAct
              ? QStringLiteral("Moved selected layers to playhead")
              : chosen == fitSelectedToWorkAreaAct
                    ? QStringLiteral("Fit selected layers to work area")
                    : QStringLiteral("Set work area to selected layers");
      timelineDebugMessage(actionText);
      update();
    }
    event->accept();
    return;
  }

  if (clipUnderCursor && composition) {
    const auto &clip = impl_->clips_[clipHit.clipIndex];
    const auto layer = composition->layerById(clip.layerId);
    if (chosen == renameClipAct && layer) {
      bool accepted = false;
      const QString name = QInputDialog::getText(
          this, tt("layer_panel.rename_layer_title", "Rename Layer"),
          tt("timeline.layer_name", "Layer name"), QLineEdit::Normal,
          layer->layerName(), &accepted).trimmed();
      if (accepted && !name.isEmpty() && name != layer->layerName()) {
        if (auto *svc = ArtifactProjectService::instance()) {
          if (!svc->renameLayerInCurrentComposition(clip.layerId, name)) {
            timelineDebugMessage(
                tt("timeline.rename_layer_failed", "Failed to rename layer"));
          }
        }
      }
      event->accept();
      return;
    }
    if (chosen == editOpacityAct && layer) {
      bool accepted = false;
      const double beforeOpacity = std::clamp(
          static_cast<double>(layer->opacity()), 0.0, 1.0);
      const double opacityPercent = QInputDialog::getDouble(
          this, tt("timeline.edit_opacity", "Set Opacity"),
          tt("timeline.opacity_percent", "Opacity (%)"), beforeOpacity * 100.0,
          0.0, 100.0, 1, &accepted);
      if (accepted) {
        const double afterOpacity = opacityPercent / 100.0;
        auto command = std::make_unique<SetLayerPropertyValueCommand>(
            layer, QStringLiteral("layer.opacity"), beforeOpacity, afterOpacity,
            tt("timeline.set_opacity", "Set Layer Opacity"));
        bool applied = false;
        if (auto *undoManager = UndoManager::instance()) {
          applied = undoManager->push(std::move(command));
        } else {
          command->redo();
          applied = command->lastOperationSucceeded();
        }
        if (applied) {
          update();
        }
      }
      event->accept();
      return;
    }
    if (chosen == editBlendModeAct && layer) {
      QStringList blendModeNames;
      blendModeNames.reserve(
          static_cast<int>(BlendMode::SilhouetteLuma) + 1);
      for (int index = static_cast<int>(BlendMode::Normal);
           index <= static_cast<int>(BlendMode::SilhouetteLuma); ++index) {
        blendModeNames.append(
            BlendModeUtils::toString(static_cast<BlendMode>(index)));
      }
      const int currentIndex = std::clamp(
          static_cast<int>(layer->layerBlendType()), 0,
          static_cast<int>(std::max<qsizetype>(0, blendModeNames.size() - 1)));
      bool accepted = false;
      const QString selectedName = QInputDialog::getItem(
          this, tt("timeline.edit_blend_mode", "Set Blend Mode"),
          tt("timeline.blend_mode", "Blend mode"), blendModeNames,
          currentIndex, false, &accepted);
      const int selectedIndex = blendModeNames.indexOf(selectedName);
      if (accepted && selectedIndex >= 0 && selectedIndex != currentIndex) {
        auto command = std::make_unique<ChangeLayerBlendModeCommand>(
            layer, static_cast<LAYER_BLEND_TYPE>(selectedIndex));
        bool applied = false;
        if (auto *undoManager = UndoManager::instance()) {
          applied = undoManager->push(std::move(command));
        } else {
          command->redo();
          applied = command->lastOperationSucceeded();
        }
        if (applied) {
          update();
        }
      }
      event->accept();
      return;
    }
    if (chosen == editImageColorSpaceAct) {
      const auto imageLayer =
          ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer);
      if (imageLayer) {
        QStringList colorSpaces{QStringLiteral("Auto")};
        colorSpaces.append(
            ArtifactOCIOManager::instance()->availableWorkingSpaces());
        colorSpaces.removeDuplicates();
        const QString beforeColorSpace = imageLayer->inputColorSpace();
        const int currentIndex = static_cast<int>(std::max<qsizetype>(
            0, colorSpaces.indexOf(beforeColorSpace.isEmpty()
                                       ? QStringLiteral("Auto")
                                       : beforeColorSpace)));
        bool accepted = false;
        const QString selectedColorSpace = QInputDialog::getItem(
            this, tt("timeline.edit_image_color_space", "Set Input Color Space"),
            tt("timeline.input_color_space", "Input color space"), colorSpaces,
            currentIndex, false, &accepted);
        if (accepted) {
          const QString afterColorSpace =
              selectedColorSpace == QStringLiteral("Auto") ? QString()
                                                            : selectedColorSpace;
          auto command = std::make_unique<SetLayerPropertyValueCommand>(
              layer, QStringLiteral("image.inputColorSpace"), beforeColorSpace,
              afterColorSpace,
              tt("timeline.set_image_color_space", "Set Image Input Color Space"));
          bool applied = false;
          if (auto *undoManager = UndoManager::instance()) {
            applied = undoManager->push(std::move(command));
          } else {
            command->redo();
            applied = command->lastOperationSucceeded();
          }
          if (applied) {
            update();
          }
        }
      }
      event->accept();
      return;
    }
    if (chosen == toggleImageFitToLayerAct) {
      const auto imageLayer =
          ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer);
      if (imageLayer) {
        const bool beforeFit = imageLayer->fitToLayer();
        auto command = std::make_unique<SetLayerPropertyValueCommand>(
            layer, QStringLiteral("image.fitToLayer"), beforeFit, !beforeFit,
            !beforeFit ? tt("timeline.enable_image_fit", "Fit Image to Layer")
                       : tt("timeline.disable_image_fit", "Disable Fit to Layer"));
        bool applied = false;
        if (auto *undoManager = UndoManager::instance()) {
          applied = undoManager->push(std::move(command));
        } else {
          command->redo();
          applied = command->lastOperationSucceeded();
        }
        if (applied) {
          update();
        }
      }
      event->accept();
      return;
    }
    if (chosen == editImageTransferFunctionAct) {
      const auto imageLayer =
          ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer);
      if (imageLayer) {
        const QStringList transferFunctions{
            QStringLiteral("Auto"), QStringLiteral("linear"),
            QStringLiteral("sRGB"), QStringLiteral("gamma22"),
            QStringLiteral("gamma24"), QStringLiteral("gamma26"),
            QStringLiteral("Rec709"), QStringLiteral("PQ/ST2084"),
            QStringLiteral("HLG"), QStringLiteral("ACEScc"),
            QStringLiteral("ACEScct"), QStringLiteral("SLog3")};
        const QString beforeTransfer = imageLayer->inputTransferFunction();
        const int currentIndex = static_cast<int>(std::max<qsizetype>(
            0, transferFunctions.indexOf(beforeTransfer.isEmpty()
                                              ? QStringLiteral("Auto")
                                              : beforeTransfer)));
        bool accepted = false;
        const QString selectedTransfer = QInputDialog::getItem(
            this, tt("timeline.edit_image_transfer", "Set Input Transfer"),
            tt("timeline.input_transfer", "Input transfer"),
            transferFunctions, currentIndex, false, &accepted);
        if (accepted) {
          const QString afterTransfer =
              selectedTransfer == QStringLiteral("Auto") ? QString() : selectedTransfer;
          auto command = std::make_unique<SetLayerPropertyValueCommand>(
              layer, QStringLiteral("image.inputTransferFunction"),
              beforeTransfer, afterTransfer,
              tt("timeline.set_image_transfer", "Set Image Input Transfer"));
          bool applied = false;
          if (auto *undoManager = UndoManager::instance()) {
            applied = undoManager->push(std::move(command));
          } else {
            command->redo();
            applied = command->lastOperationSucceeded();
          }
          if (applied) {
            update();
          }
        }
      }
      event->accept();
      return;
    }
    if (chosen == editImageSequenceFrameRateAct) {
      const auto imageLayer =
          ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer);
      if (imageLayer && imageLayer->isImageSequence()) {
        bool accepted = false;
        const double beforeFps = imageLayer->sequenceFrameRate();
        const double fps = QInputDialog::getDouble(
            this,
            tt("timeline.edit_image_sequence_fps", "Set Image Sequence FPS"),
            tt("timeline.sequence_fps", "Sequence FPS"),
            beforeFps > 0.0 ? beforeFps : 24.0, 0.001, 1000.0, 3, &accepted);
        if (accepted) {
          auto command = std::make_unique<SetLayerPropertyValueCommand>(
              layer, QStringLiteral("image.sequenceFrameRate"), beforeFps, fps,
              tt("timeline.set_image_sequence_fps", "Set Image Sequence FPS"));
          bool applied = false;
          if (auto *undoManager = UndoManager::instance()) {
            applied = undoManager->push(std::move(command));
          } else {
            command->redo();
            applied = command->lastOperationSucceeded();
          }
          if (applied) {
            update();
          }
        }
      }
      event->accept();
      return;
    }
    if (chosen == revealProxyFolderAct) {
      const auto videoLayer =
          ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
      const QString proxyPath = videoLayer ? videoLayer->proxyPath().trimmed()
                                           : QString();
      const QString folderPath = QFileInfo(proxyPath).absolutePath();
      if (!folderPath.isEmpty() && QFileInfo(folderPath).isDir()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folderPath));
      } else {
        timelineDebugMessage(
            tt("timeline.proxy_folder_unavailable", "Proxy folder is unavailable"));
      }
      event->accept();
      return;
    }
    if (chosen == editAudioPlaybackRateAct) {
      const auto audioLayer =
          ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer);
      if (audioLayer) {
        bool accepted = false;
        const double beforeRate = audioLayer->playbackRate();
        const double rate = QInputDialog::getDouble(
            this, tt("timeline.edit_audio_playback_rate", "Set Audio Playback Rate"),
            tt("timeline.playback_rate", "Playback rate"), beforeRate,
            0.1, 8.0, 2, &accepted);
        if (accepted) {
          auto command = std::make_unique<SetLayerPropertyValueCommand>(
              layer, QStringLiteral("audio.playbackRate"), beforeRate, rate,
              tt("timeline.set_audio_playback_rate", "Set Audio Playback Rate"));
          bool applied = false;
          if (auto *undoManager = UndoManager::instance()) {
            applied = undoManager->push(std::move(command));
          } else {
            command->redo();
            applied = command->lastOperationSucceeded();
          }
          if (applied && clipHit.clipIndex >= 0 &&
              clipHit.clipIndex < impl_->clips_.size()) {
            impl_->clips_[clipHit.clipIndex].audioPlaybackRate = rate;
            update();
          }
        }
      }
      event->accept();
      return;
    }
    if (chosen == editVideoPlaybackSpeedAct || chosen == toggleVideoLoopAct) {
      const auto videoLayer =
          ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
      if (videoLayer) {
        if (chosen == editVideoPlaybackSpeedAct) {
          bool accepted = false;
          const double beforeSpeed = videoLayer->playbackSpeed();
          const double speed = QInputDialog::getDouble(
              this, tt("timeline.edit_video_playback_speed", "Set Playback Speed"),
              tt("timeline.playback_speed", "Playback speed"), beforeSpeed,
              0.1, 8.0, 2, &accepted);
          if (accepted) {
            auto command = std::make_unique<SetLayerPropertyValueCommand>(
                layer, QStringLiteral("video.playbackSpeed"), beforeSpeed,
                speed,
                tt("timeline.set_video_playback_speed", "Set Video Playback Speed"));
            bool applied = false;
            if (auto *undoManager = UndoManager::instance()) {
              applied = undoManager->push(std::move(command));
            } else {
              command->redo();
              applied = command->lastOperationSucceeded();
            }
            if (applied) {
              update();
            }
          }
        } else {
          const bool beforeLoop = videoLayer->isLoopEnabled();
          auto command = std::make_unique<SetLayerPropertyValueCommand>(
              layer, QStringLiteral("video.loopEnabled"), beforeLoop,
              !beforeLoop,
              !beforeLoop ? tt("timeline.enable_video_loop", "Enable Video Loop")
                          : tt("timeline.disable_video_loop", "Disable Video Loop"));
          bool applied = false;
          if (auto *undoManager = UndoManager::instance()) {
            applied = undoManager->push(std::move(command));
          } else {
            command->redo();
            applied = command->lastOperationSucceeded();
          }
          if (applied) {
            update();
          }
        }
      }
      event->accept();
      return;
    }
    if (chosen == toggleAudioReverseAct) {
      const auto audioLayer =
          ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer);
      if (audioLayer) {
        const bool beforeReversed = audioLayer->isReversed();
        const bool afterReversed = !beforeReversed;
        auto command = std::make_unique<SetLayerPropertyValueCommand>(
            layer, QStringLiteral("audio.reversed"), beforeReversed,
            afterReversed,
            afterReversed
                ? tt("timeline.reverse_audio", "Reverse Audio Playback")
                : tt("timeline.play_audio_forward", "Play Audio Forward"));
        bool applied = false;
        if (auto *undoManager = UndoManager::instance()) {
          applied = undoManager->push(std::move(command));
        } else {
          command->redo();
          applied = command->lastOperationSucceeded();
        }
        if (applied && clipHit.clipIndex >= 0 &&
            clipHit.clipIndex < impl_->clips_.size()) {
          impl_->clips_[clipHit.clipIndex].audioReversed = afterReversed;
          update();
        }
      }
      event->accept();
      return;
    }
    if (chosen == editVideoAudioVolumeAct || chosen == editVideoAudioPanAct) {
      const auto videoLayer =
          ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
      if (videoLayer) {
        const bool editVolume = chosen == editVideoAudioVolumeAct;
        bool accepted = false;
        const double beforeValue = editVolume ? videoLayer->audioVolume()
                                              : videoLayer->audioPan();
        const double value = QInputDialog::getDouble(
            this,
            editVolume
                ? tt("timeline.edit_video_audio_volume", "Set Video Audio Volume")
                : tt("timeline.edit_video_audio_pan", "Set Video Audio Pan"),
            editVolume ? tt("timeline.video_audio_volume", "Volume (0.0 - 2.0)")
                       : tt("timeline.pan_value", "Pan (-1 left, 0 center, 1 right)"),
            beforeValue, editVolume ? 0.0 : -1.0, editVolume ? 2.0 : 1.0,
            2, &accepted);
        if (accepted) {
          auto command = std::make_unique<SetLayerPropertyValueCommand>(
              layer,
              editVolume ? QStringLiteral("video.audioVolume")
                         : QStringLiteral("video.audioPan"),
              beforeValue, value,
              editVolume ? tt("timeline.set_video_audio_volume",
                              "Set Video Audio Volume")
                         : tt("timeline.set_video_audio_pan", "Set Video Audio Pan"));
          bool applied = false;
          if (auto *undoManager = UndoManager::instance()) {
            applied = undoManager->push(std::move(command));
          } else {
            command->redo();
            applied = command->lastOperationSucceeded();
          }
          if (applied) {
            update();
          }
        }
      }
      event->accept();
      return;
    }
    if (chosen == editAudioPanAct) {
      const auto audioLayer =
          ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer);
      if (audioLayer) {
        bool accepted = false;
        const double pan = QInputDialog::getDouble(
            this, tt("timeline.edit_audio_pan", "Set Pan"),
            tt("timeline.pan_value", "Pan (-1 left, 0 center, 1 right)"),
            static_cast<double>(audioLayer->pan()), -1.0, 1.0, 2, &accepted);
        if (accepted) {
          const double beforePan = static_cast<double>(audioLayer->pan());
          auto command = std::make_unique<SetLayerPropertyValueCommand>(
              layer, QStringLiteral("audio.pan"), beforePan, pan,
              tt("timeline.set_audio_pan", "Set Audio Pan"));
          bool applied = false;
          if (auto *undoManager = UndoManager::instance()) {
            applied = undoManager->push(std::move(command));
          } else {
            command->redo();
            applied = command->lastOperationSucceeded();
          }
          if (applied && clipHit.clipIndex >= 0 &&
              clipHit.clipIndex < impl_->clips_.size()) {
            impl_->clips_[clipHit.clipIndex].audioPan = pan;
            update();
          }
        }
      }
      event->accept();
      return;
    }
    if (chosen == localizeSourceAct || chosen == relinkSharedSourceAct) {
      bool applied = false;
      if (auto *svc = ArtifactProjectService::instance()) {
        applied = chosen == localizeSourceAct
                      ? svc->localizeLayerSourceInCurrentComposition(clip.layerId)
                      : svc->relinkSharedLayerSourceInCurrentComposition(clip.layerId);
      }
      if (!applied) {
        timelineDebugMessage(
            chosen == localizeSourceAct
                ? tt("timeline.localize_source_failed", "Failed to make source local")
                : tt("timeline.relink_shared_source_failed",
                     "Failed to relink shared source"));
      }
      event->accept();
      return;
    }
    if (chosen == editAudioGainAct) {
      const auto audioLayer =
          ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer);
      if (audioLayer) {
        bool accepted = false;
        const double gainDb = QInputDialog::getDouble(
            this, tt("timeline.edit_audio_gain", "Set Clip Gain"),
            tt("timeline.clip_gain_db", "Clip gain (dB)"),
            static_cast<double>(audioLayer->clipGainDb()), -60.0, 12.0, 1,
            &accepted);
        if (accepted) {
          const double beforeGainDb = static_cast<double>(audioLayer->clipGainDb());
          auto command = std::make_unique<SetLayerPropertyValueCommand>(
              layer, QStringLiteral("audio.clipGainDb"), beforeGainDb, gainDb,
              tt("timeline.set_clip_gain", "Set Clip Gain"));
          bool applied = false;
          if (auto *undoManager = UndoManager::instance()) {
            applied = undoManager->push(std::move(command));
          } else {
            command->redo();
            applied = command->lastOperationSucceeded();
          }
          if (applied && clipHit.clipIndex >= 0 &&
              clipHit.clipIndex < impl_->clips_.size()) {
            impl_->clips_[clipHit.clipIndex].audioClipGainDb = gainDb;
            update();
          }
        }
      }
      event->accept();
      return;
    }
    if (chosen == toggleAudioMuteAct) {
      const auto audioLayer =
          ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer);
      const auto videoLayer =
          ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
      if (audioLayer || videoLayer) {
        const bool beforeMuted = audioLayer ? audioLayer->isMuted()
                                            : videoLayer->isAudioMuted();
        const bool afterMuted = !beforeMuted;
        auto command = std::make_unique<SetLayerPropertyValueCommand>(
            layer, audioLayer ? QStringLiteral("audio.muted")
                              : QStringLiteral("video.audioMuted"),
            beforeMuted, afterMuted,
            afterMuted ? tt("timeline.mute_audio", "Mute Audio")
                       : tt("timeline.unmute_audio", "Unmute Audio"));
        bool applied = false;
        if (auto *undoManager = UndoManager::instance()) {
          applied = undoManager->push(std::move(command));
        } else {
          command->redo();
          applied = command->lastOperationSucceeded();
        }
        if (applied && clipHit.clipIndex >= 0 &&
            clipHit.clipIndex < impl_->clips_.size()) {
          impl_->clips_[clipHit.clipIndex].audioMuted = afterMuted;
          touchTimelineVisuals();
          update();
        }
      }
      event->accept();
      return;
    }
    if (chosen == editAudioFadesAct) {
      const auto audioLayer =
          ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer);
      if (!audioLayer) {
        event->accept();
        return;
      }
      bool accepted = false;
      const double fadeInSeconds = QInputDialog::getDouble(
          this, tt("timeline.edit_audio_fades_title", "Set Audio Fades"),
          tt("timeline.fade_in_seconds", "Fade in (seconds)"),
          std::max(0.0, static_cast<double>(audioLayer->fadeInSeconds())),
          0.0, 3600.0, 2, &accepted);
      if (!accepted) {
        event->accept();
        return;
      }
      const double fadeOutSeconds = QInputDialog::getDouble(
          this, tt("timeline.edit_audio_fades_title", "Set Audio Fades"),
          tt("timeline.fade_out_seconds", "Fade out (seconds)"),
          std::max(0.0, static_cast<double>(audioLayer->fadeOutSeconds())),
          0.0, 3600.0, 2, &accepted);
      if (!accepted) {
        event->accept();
        return;
      }
      const QVariant beforeFadeIn = static_cast<double>(audioLayer->fadeInSeconds());
      const QVariant beforeFadeOut = static_cast<double>(audioLayer->fadeOutSeconds());
      auto command = std::make_unique<MacroUndoCommand>(
          tt("timeline.set_audio_fades", "Set Audio Fades"));
      command->addChild(std::make_unique<SetLayerPropertyValueCommand>(
          layer, QStringLiteral("audio.fadeInSeconds"), beforeFadeIn,
          fadeInSeconds, tt("timeline.set_audio_fade_in", "Set Audio Fade In")));
      command->addChild(std::make_unique<SetLayerPropertyValueCommand>(
          layer, QStringLiteral("audio.fadeOutSeconds"), beforeFadeOut,
          fadeOutSeconds, tt("timeline.set_audio_fade_out", "Set Audio Fade Out")));
      bool applied = false;
      if (auto *undoManager = UndoManager::instance()) {
        applied = undoManager->push(std::move(command));
      } else {
        command->redo();
        applied = command->lastOperationSucceeded();
      }
      if (!applied) {
        timelineDebugMessage(
            tt("timeline.set_audio_fades_failed", "Failed to set audio fades"));
      } else if (clipHit.clipIndex >= 0 &&
                 clipHit.clipIndex < impl_->clips_.size()) {
        auto &updatedClip = impl_->clips_[clipHit.clipIndex];
        const double fps = safeTimelineFrameRate(composition);
        updatedClip.audioFadeInFrames = std::clamp(
            fadeInSeconds * fps, 0.0, updatedClip.durationFrame);
        updatedClip.audioFadeOutFrames = std::clamp(
            fadeOutSeconds * fps, 0.0, updatedClip.durationFrame);
        update();
      }
      event->accept();
      return;
    }
    if (chosen == relinkSourceAct && layer) {
      QString sourcePath;
      QString sourceFilter = tt("timeline.media_files", "Media Files (*.*)");
      QString dialogTitle = tt("timeline.relink_source_title", "Relink Source");
      if (const auto audioLayer =
              ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer)) {
        sourcePath = audioLayer->sourcePath().trimmed();
        sourceFilter = tt("timeline.audio_files",
                          "Audio Files (*.wav *.mp3 *.aac *.m4a *.flac *.ogg *.opus *.aiff *.wma);;All Files (*.*)");
      } else if (const auto imageLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer)) {
        sourcePath = imageLayer->sourcePath().trimmed();
        sourceFilter = tt("timeline.image_files",
                          "Image Files (*.png *.jpg *.jpeg *.bmp *.gif *.tga *.tif *.tiff *.dpx *.webp *.hdr *.exr *.ico *.dds *.ktx *.psd *.psb);;All Files (*.*)");
      } else if (const auto videoLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
        sourcePath = videoLayer->sourcePath().trimmed();
        sourceFilter = tt("timeline.video_files",
                          "Video Files (*.mp4 *.mov *.mkv *.avi *.webm *.m4v *.mpg *.mpeg *.mxf *.gif);;All Files (*.*)");
      }
      const QString selectedPath = QFileDialog::getOpenFileName(
          this, dialogTitle,
          sourcePath.isEmpty() ? QString() : QFileInfo(sourcePath).absolutePath(),
          sourceFilter);
      if (!selectedPath.isEmpty()) {
        if (auto *svc = ArtifactProjectService::instance()) {
          if (!svc->replaceLayerSourceInCurrentComposition(clip.layerId,
                                                            selectedPath)) {
            timelineDebugMessage(
                tt("timeline.relink_source_failed", "Failed to relink source"));
          }
        }
      }
      event->accept();
      return;
    }
    if (chosen == revealSourceFolderAct && layer) {
      QString sourcePath;
      if (const auto audioLayer =
              ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer)) {
        sourcePath = audioLayer->sourcePath().trimmed();
      } else if (const auto imageLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer)) {
        sourcePath = imageLayer->sourcePath().trimmed();
      } else if (const auto videoLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
        sourcePath = videoLayer->sourcePath().trimmed();
      }
      const QString folderPath = QFileInfo(sourcePath).absolutePath();
      if (!folderPath.isEmpty() && QFileInfo(folderPath).isDir()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folderPath));
      } else {
        timelineDebugMessage(
            tt("timeline.source_folder_unavailable", "Source folder is unavailable"));
      }
      event->accept();
      return;
    }
    if (chosen == splitClipAct) {
      if (auto *svc = ArtifactProjectService::instance()) {
        svc->splitLayerWithUndo(composition->id(), clip.layerId);
      }
      event->accept();
      return;
    }
    if (chosen == duplicateClipAct) {
      if (auto *svc = ArtifactProjectService::instance()) {
        // This view only emits projectChanged after a local edit has already
        // been applied. Do not add ArtifactProjectService signal/slot wiring
        // here; keep refresh propagation on the service side or via the local
        // EventBus in higher-level widgets.
        svc->duplicateLayerInCurrentComposition(clip.layerId);
      }
      event->accept();
      return;
    }
    if (chosen == deleteClipAct) {
      if (auto *svc = ArtifactProjectService::instance()) {
        svc->removeLayerFromComposition(composition->id(), clip.layerId);
      }
      event->accept();
      return;
    }
  if (layer && (chosen == moveStartClipAct || chosen == trimInClipAct ||
                  chosen == trimOutClipAct || chosen == rippleTrimOutClipAct ||
                  chosen == rippleTrimInClipAct ||
                  chosen == rippleDeleteClipAct)) {
      const qint64 currentFrame = static_cast<qint64>(std::llround(
          std::clamp(impl_->currentFrame_, 0.0,
                     std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)))));
      bool changed = false;
      if (chosen == moveStartClipAct) {
        changed = applyTimelineLayerRangeEdit(layer, currentFrame, 0, true);
      } else if (chosen == trimInClipAct) {
        changed = applyTimelineLayerRangeEdit(layer, currentFrame, 0, false);
      } else if (chosen == trimOutClipAct) {
        const qint64 duration = layer->outPoint().framePosition() -
                                layer->inPoint().framePosition();
        changed = applyTimelineLayerRangeEdit(layer, currentFrame - duration,
                                              duration, false);
      } else if (chosen == rippleTrimOutClipAct) {
        const auto beforeLayers =
            collectRippleLaterLayers(composition, layer->id(),
                                     layer->outPoint().framePosition());
        QVector<ArtifactAbstractLayerPtr> snapshotLayers;
        snapshotLayers.reserve(beforeLayers.size() + 1);
        snapshotLayers.push_back(layer);
        for (const auto &laterLayer : beforeLayers) {
          snapshotLayers.push_back(laterLayer);
        }
        const auto beforeSnapshots =
            captureTimelineLayerStateSnapshots(composition, snapshotLayers);
        if (auto *mgr = UndoManager::instance()) {
          changed = mgr->push(std::make_unique<RippleTrimOutCommand>(
              composition->id(), layer->id(), currentFrame,
              std::move(beforeSnapshots)));
        } else {
          changed = applyTimelineRippleTrimOut(composition->id(),
                                               layer->id().toString(),
                                               currentFrame);
        }
      } else if (chosen == rippleTrimInClipAct) {
        // Phase 2: Ripple Trim In。target と後続を snapshot に束ねて1コマンド化。
        const auto beforeLayers =
            collectRippleLaterLayers(composition, layer->id(),
                                     layer->inPoint().framePosition());
        QVector<ArtifactAbstractLayerPtr> snapshotLayers;
        snapshotLayers.reserve(beforeLayers.size() + 1);
        snapshotLayers.push_back(layer);
        for (const auto &laterLayer : beforeLayers) {
          snapshotLayers.push_back(laterLayer);
        }
        const auto beforeSnapshots =
            captureTimelineLayerStateSnapshots(composition, snapshotLayers);
        if (auto *mgr = UndoManager::instance()) {
          changed = mgr->push(std::make_unique<RippleTrimInCommand>(
              composition->id(), layer->id(), currentFrame,
              std::move(beforeSnapshots)));
        } else {
          changed = applyTimelineRippleTrimIn(composition->id(),
                                              layer->id().toString(),
                                              currentFrame);
        }
      } else if (chosen == rippleDeleteClipAct) {
        // Phase 2: Ripple Delete (Close Gap)。target を 0 幅に潰して後続を詰める。
        // レイヤー完全削除はしない（Undo の安全性のため）。完全削除が必要なら
        // 既存の「Delete Layer」を使う。
        const auto beforeLayers =
            collectRippleLaterLayers(composition, layer->id(),
                                     layer->inPoint().framePosition());
        QVector<ArtifactAbstractLayerPtr> snapshotLayers;
        snapshotLayers.reserve(beforeLayers.size() + 1);
        snapshotLayers.push_back(layer);
        for (const auto &laterLayer : beforeLayers) {
          snapshotLayers.push_back(laterLayer);
        }
        const auto beforeSnapshots =
            captureTimelineLayerStateSnapshots(composition, snapshotLayers);
        if (auto *mgr = UndoManager::instance()) {
          changed = mgr->push(std::make_unique<RippleDeleteCommand>(
              composition->id(), layer->id(),
              std::move(beforeSnapshots)));
        } else {
          changed = applyTimelineRippleDelete(composition->id(),
                                              layer->id().toString());
        }
      }
      if (changed) {
        // This view only emits projectChanged after a local edit has already
        // been applied. Do not add ArtifactProjectService signal/slot wiring
        // here; keep refresh propagation on the service side or via the local
        // EventBus in higher-level widgets.
        timelineDebugMessage(
            QStringLiteral("Edited %1 at F%2")
                .arg(clip.title.isEmpty() ? clip.clipId : clip.title)
                .arg(currentFrame));
      }
      event->accept();
      return;
    }
  }

  if (chosen == editSourceTextAct) {
    const auto editLayer =
        composition ? composition->layerById(targetLayerId)
                    : ArtifactAbstractLayerPtr{};
    if (!editLayer) {
      event->accept();
      return;
    }

    const auto textLayer =
        ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(editLayer);
    if (!textLayer) {
      event->accept();
      return;
    }

    const QString currentText = textLayer->sourceTextAtFrame(contextFrame);
    const auto textProperty = textLayer->getProperty(QStringLiteral("text.value"));
    const auto beforeKeyframes =
        textProperty ? textProperty->getKeyFrames()
                     : std::vector<ArtifactCore::KeyFrame>{};
    bool ok = false;
    const QString editedText = QInputDialog::getMultiLineText(
        this, tt("timeline.edit_source_text_title", "Edit Source Text"),
        tt("timeline.edit_source_text_prompt", "Source text at the playhead:"),
        currentText, &ok);
    if (!ok) {
      event->accept();
      return;
    }

    auto afterKeyframes = beforeKeyframes;
    ArtifactCore::KeyFrame editedKeyframe;
    editedKeyframe.time =
        RationalTime(contextFrame, timelineFrameRateScale(composition));
    editedKeyframe.value = editedText;
    editedKeyframe.interpolation = ArtifactCore::InterpolationType::Constant;
    auto existing = std::find_if(afterKeyframes.begin(), afterKeyframes.end(),
                                 [editedKeyframe](const ArtifactCore::KeyFrame &keyframe) {
                                   return keyframe.time == editedKeyframe.time;
                                 });
    if (existing != afterKeyframes.end()) {
      *existing = editedKeyframe;
    } else {
      afterKeyframes.push_back(editedKeyframe);
    }
    if (auto *mgr = UndoManager::instance()) {
      if (!mgr->push(std::make_unique<SetLayerPropertyKeyframesCommand>(
              editLayer, QStringLiteral("text.value"), beforeKeyframes,
              afterKeyframes, QStringLiteral("Edit Source Text")))) {
        restorePropertyKeyframesLocalForWidget(textProperty, beforeKeyframes);
        event->accept();
        return;
      }
    } else {
      textLayer->setSourceTextAtFrame(contextFrame, editedText);
    }
    timelineDebugMessage(
        QStringLiteral("Edited Source Text at F%1").arg(contextFrame));
    update();
    event->accept();
    return;
  }

  if (!canEditFocusedProperty ||
      (chosen != addKeyframeAct && chosen != removeKeyframeAct &&
       chosen != addMarkerFrameAct && chosen != removeMarkerFrameAct)) {
    event->accept();
    return;
  }

  const bool removeKeyframes =
      (chosen == removeKeyframeAct || chosen == removeMarkerFrameAct);
  const qint64 editFrame = contextFrame;
  const auto layer =
      composition ? composition->layerById(targetLayerId)
                  : ArtifactAbstractLayerPtr{};
  const bool changed = applyKeyframeEditAtFrame(
      composition, layer, targetPropertyPath, editFrame, removeKeyframes);

  if (changed) {
    const QString actionText =
        removeKeyframes ? QStringLiteral("Removed") : QStringLiteral("Added");
    timelineDebugMessage(
        QStringLiteral("%1 keyframe at F%2 for %3")
            .arg(actionText)
            .arg(editFrame)
            .arg(targetPropertyPath));
    update();
  }

  event->accept();
}

bool ArtifactTimelineTrackPainterView::handleNavigationWheel(
    const QPointF& position, const QPoint& angle,
    const Qt::KeyboardModifiers modifiers) {
  if (angle.isNull()) return false;

  if (modifiers & Qt::ControlModifier) {
    const double steps = static_cast<double>(angle.y()) / 120.0;
    if (steps == 0.0) {
      return false;
    }

    if (modifiers & Qt::AltModifier) {
      const double scale = std::pow(1.12, steps);
      QVector<int> resizedHeights = impl_->trackHeights_;
      const int oldHeight = resizedHeights.isEmpty() ? kDefaultTrackHeight
                                                     : resizedHeights.front();
      int newHeight =
          static_cast<int>(std::lround(static_cast<double>(oldHeight) * scale));
      newHeight = std::clamp(newHeight, 16, 160);
      if (newHeight == oldHeight) {
        return false;
      }
      for (auto &height : resizedHeights) {
        height = std::clamp(
            static_cast<int>(std::lround(static_cast<double>(height) * scale)),
            16, 160);
      }
      setTrackHeights(resizedHeights);
      ArtifactCore::globalEventBus().publish<TimelineTrackRowHeightChangedEvent>(
          TimelineTrackRowHeightChangedEvent{newHeight});
      return true;
    }

    const double mouseX = position.x();
    const double oldPpf = std::max<double>(0.001, static_cast<double>(impl_->pixelsPerFrame_));
    const double anchorFrame = (mouseX + impl_->horizontalOffset_) / oldPpf;
    const double scale = std::pow(1.12, steps);
    const double newPpf = std::clamp(oldPpf * scale, 0.05, 64.0);
    const double newOffset = anchorFrame * newPpf - mouseX;

    setPixelsPerFrame(newPpf);
    setHorizontalOffset(newOffset);
    ArtifactCore::globalEventBus().publish<TimelineZoomLevelChangedEvent>(
        TimelineZoomLevelChangedEvent{newPpf * 100.0});
    return true;
  }

  const double delta = static_cast<double>(angle.y()) / 120.0 * 40.0;
  if (modifiers & Qt::ShiftModifier) {
    setHorizontalOffset(impl_->horizontalOffset_ - delta);
  } else {
    setVerticalOffset(std::max(0.0, impl_->verticalOffset_ - delta));
  }
  return true;
}

void ArtifactTimelineTrackPainterView::wheelEvent(QWheelEvent *event) {
  if (!event) return;
  if (handleNavigationWheel(event->position(), event->angleDelta(),
                            event->modifiers())) {
    event->accept();
  } else {
    event->ignore();
  }
}

bool ArtifactTimelineTrackPainterView::handleNavigationPan(
    const Qt::MouseButton changedButton, const QPointF& position,
    const Qt::MouseButtons buttons, const Qt::KeyboardModifiers modifiers) {
  if (!impl_) return false;
  if (changedButton == Qt::MiddleButton && !impl_->panning_ &&
      (buttons & Qt::MiddleButton)) {
    impl_->panning_ = true;
    impl_->lastPanPoint_ = position.toPoint();
    impl_->panModifiers_ = modifiers;
    setCursor(Qt::ClosedHandCursor);
    return true;
  }
  if (impl_->panning_ && (buttons & Qt::MiddleButton)) {
    const QPoint current = position.toPoint();
    const QPoint delta = current - impl_->lastPanPoint_;
    impl_->lastPanPoint_ = current;
    if (!(impl_->panModifiers_ & Qt::AltModifier) && delta.x() != 0)
      setHorizontalOffset(impl_->horizontalOffset_ - delta.x());
    if (!(impl_->panModifiers_ & Qt::ShiftModifier) && delta.y() != 0)
      setVerticalOffset(std::max(0.0, impl_->verticalOffset_ - delta.y()));
    return true;
  }
  if (changedButton == Qt::MiddleButton && impl_->panning_) {
    impl_->panning_ = false;
    impl_->panModifiers_ = Qt::NoModifier;
    setCursor(Qt::ArrowCursor);
    return true;
  }
  return false;
}

void ArtifactTimelineTrackPainterView::keyPressEvent(QKeyEvent *event) {
  if (!event || !impl_) {
    QWidget::keyPressEvent(event);
    return;
  }

  const auto &shortcuts = ArtifactCore::ShortcutBindings::instance();
  const auto zoomTimelineBy = [this](const double scale) {
    const double oldPpf = std::max<double>(0.001, static_cast<double>(impl_->pixelsPerFrame_));
    const double newPpf = clampPixelsPerFrame(oldPpf * scale);
    if (std::abs(newPpf - oldPpf) < 0.0001) {
      return false;
    }
    const double anchorX = static_cast<double>(std::max(1, width())) * 0.5;
    const double anchorFrame = (anchorX + impl_->horizontalOffset_) / oldPpf;
    setPixelsPerFrame(newPpf);
    setHorizontalOffset(anchorFrame * newPpf - anchorX);
    ArtifactCore::globalEventBus().publish<TimelineZoomLevelChangedEvent>(
        TimelineZoomLevelChangedEvent{newPpf * 100.0});
    return true;
  };

  if (shortcuts.matchesInContext(event, ArtifactCore::ShortcutId::TimelineZoomIn, QStringLiteral("Workspace.Timeline"))) {
    if (zoomTimelineBy(1.12)) {
      event->accept();
      return;
    }
  } else if (shortcuts.matchesInContext(event, ArtifactCore::ShortcutId::TimelineZoomOut, QStringLiteral("Workspace.Timeline"))) {
    if (zoomTimelineBy(1.0 / 1.12)) {
      event->accept();
      return;
    }
  } else if (shortcuts.matchesInContext(event, ArtifactCore::ShortcutId::TimelineZoomReset, QStringLiteral("Workspace.Timeline"))) {
    const double oldPpf = std::max<double>(0.001, static_cast<double>(impl_->pixelsPerFrame_));
    if (std::abs(oldPpf - 2.0) > 0.0001) {
      const double anchorX = static_cast<double>(std::max(1, width())) * 0.5;
      const double anchorFrame = (anchorX + impl_->horizontalOffset_) / oldPpf;
      setPixelsPerFrame(2.0);
      setHorizontalOffset(anchorFrame * 2.0 - anchorX);
      ArtifactCore::globalEventBus().publish<TimelineZoomLevelChangedEvent>(
          TimelineZoomLevelChangedEvent{200.0});
      event->accept();
      return;
    }
  }

  if (!(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
    if (event->key() == Qt::Key_O) {
      impl_->proportionalEditingEnabled_ = !impl_->proportionalEditingEnabled_;
      timelineDebugMessage(
          impl_->proportionalEditingEnabled_
              ? QStringLiteral("Timeline proportional editing enabled")
              : QStringLiteral("Timeline proportional editing disabled"));
      update();
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_BracketLeft ||
        event->key() == Qt::Key_BracketRight) {
      const double scale =
          event->key() == Qt::Key_BracketLeft ? (1.0 / 1.15) : 1.15;
      impl_->proportionalEditRadius_ =
          std::clamp(impl_->proportionalEditRadius_ * scale,
                     kMinTimelineProportionalRadius,
                     kMaxTimelineProportionalRadius);
      timelineDebugMessage(
          QStringLiteral("Timeline proportional radius: %1f")
              .arg(QString::number(impl_->proportionalEditRadius_, 'f', 1)));
      update();
      event->accept();
      return;
    }
  }

  if (shortcuts.matchesInContext(event, ArtifactCore::ShortcutId::LayerDeleteSelected, QStringLiteral("Workspace.Timeline"))) {
    const auto selection = ArtifactLayerSelectionManager::instance();
    const auto selectedLayers = selection ? selection->selectedLayers()
                                          : QSet<ArtifactAbstractLayerPtr>{};
    if (!selectedLayers.isEmpty() && deleteSelectedLayersFromTimeline(this)) {
      event->accept();
      return;
    }
  }

  if (shortcuts.matchesInContext(event, ArtifactCore::ShortcutId::TimelineSplitLayerAtPlayhead, QStringLiteral("Workspace.Timeline"))) {
    if (auto *activeContext = ArtifactActiveContextService::instance()) {
      activeContext->splitLayerAtCurrentTime();
      event->accept();
      return;
    }
  }

  const int key = event->key();
  auto selectedIndices = selectedMarkerIndices(impl_->keyframeMarkers_);
  if (selectedIndices.isEmpty() && impl_->hoverMarkerIndex_ >= 0 &&
      impl_->hoverMarkerIndex_ < impl_->keyframeMarkers_.size()) {
    selectedIndices.push_back(impl_->hoverMarkerIndex_);
  }
  if (!selectedIndices.isEmpty()) {
    const int key = event->key();
    if (key == Qt::Key_Escape) {
      clearKeyframeSelection();
      event->accept();
      return;
    }
    if (shortcuts.matchesInContext(event, ArtifactCore::ShortcutId::TimelineRemoveKeyframeAtPlayhead, QStringLiteral("Workspace.Timeline")) ||
        key == Qt::Key_Backspace) {
      if (deleteSelectedKeyframeMarkers()) {
        event->accept();
        return;
      }
      QWidget::keyPressEvent(event);
      return;
    }
  }
  if ((event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) &&
      (event->modifiers() & Qt::AltModifier) &&
      !(event->modifiers() & Qt::ControlModifier)) {
    const auto composition =
        ArtifactProjectService::instance()
            ? ArtifactProjectService::instance()->currentComposition().lock()
            : ArtifactCompositionPtr{};
    auto *selectionManager = ArtifactLayerSelectionManager::instance();
    if (composition && selectionManager) {
      const bool isShift = event->modifiers() & Qt::ShiftModifier;
      const qint64 step = isShift ? 10 : 1;
      const qint64 direction = (event->key() == Qt::Key_Right) ? 1 : -1;
      const qint64 delta = direction * step;

      auto selectedLayers = selectionManager->selectedLayers();
      if (selectedLayers.isEmpty()) {
        if (auto current = selectionManager->currentLayer()) {
          selectedLayers.insert(current);
        }
      }

      QVector<ArtifactAbstractLayerPtr> layers;
      for (const auto &layer : selectedLayers) {
        if (layer && !layer->isTimingLocked()) {
          layers.push_back(layer);
        }
      }

      if (!layers.isEmpty()) {
        auto macro =
            std::make_unique<MacroUndoCommand>(QStringLiteral("Slide Clips"));
        int commandCount = 0;
        for (const auto &layer : layers) {
          if (!layer) {
            continue;
          }
          const QVector<ArtifactAbstractLayerPtr> singleLayer{layer};
          const auto beforeSnapshots =
              captureTimelineLayerStateSnapshots(composition, singleLayer);
          macro->addChild(std::make_unique<SlideClipCommand>(
              composition->id(), layer->id(),
              layer->inPoint().framePosition() + delta, beforeSnapshots));
          ++commandCount;
        }

        if (commandCount > 0) {
          bool recorded = false;
          if (auto *mgr = UndoManager::instance()) {
            recorded = mgr->push(std::move(macro));
          } else {
            macro->redo();
            recorded = macro->lastOperationSucceeded();
          }
          if (recorded) {
            timelineDebugMessage(
                QStringLiteral("Slid %1 layer(s) by %2 frame(s)")
                    .arg(commandCount)
                    .arg(delta));
          }
          event->accept();
          return;
        }
      }
    }
  }
  if (resolveTimelineAction(event) == ArtifactTimelineAction::CleanKeyframes) {
    ArtifactCompositionPtr currentComposition;
    if (auto *svc = ArtifactProjectService::instance()) {
      currentComposition = svc->currentComposition().lock();
    }
    QVector<KeyframeMarkerVisual> cleanTargets = selectedKeyframeMarkers();
    if (cleanTargets.isEmpty() && impl_->hoverMarkerIndex_ >= 0 &&
        impl_->hoverMarkerIndex_ < impl_->keyframeMarkers_.size()) {
      cleanTargets.push_back(impl_->keyframeMarkers_[impl_->hoverMarkerIndex_]);
    }
    const QVector<KeyframePropertyRef> cleanTargetRefs =
        collectPropertyRefsFromMarkers(cleanTargets);
    if (currentComposition && !cleanTargetRefs.isEmpty()) {
      const auto beforeSnapshots =
          captureKeyframePropertySnapshots(currentComposition, cleanTargetRefs);
      int removedCount = 0;
      const bool changed = cleanNearDuplicateKeyframes(currentComposition,
                                                       cleanTargetRefs,
                                                       &removedCount);
      if (changed) {
        const auto afterSnapshots =
            captureKeyframePropertySnapshots(currentComposition, cleanTargetRefs);
        if (auto *mgr = UndoManager::instance()) {
          QPointer<ArtifactTimelineTrackPainterView> self(this);
          if (!pushTimelineKeyframeSnapshotWithRollback(
                  mgr, std::make_unique<TimelineKeyframeSnapshotCommand>(
              QStringLiteral("Clean Keyframes"),
              TimelineKeyframeSnapshotCommand::Operation{
              [self, currentComposition, afterSnapshots]() {
                const bool applied =
                    applyKeyframePropertySnapshots(currentComposition,
                                                   afterSnapshots);
                if (!self) {
                  return applied;
                }
                ArtifactLayerSelectionManager *selectionManager = nullptr;
                if (auto *app = ArtifactApplicationManager::instance()) {
                  selectionManager = app->layerSelectionManager();
                }
                self->syncSelectionState(currentComposition, selectionManager,
                                         self->impl_->trackRows_, true);
                return applied;
              }},
              TimelineKeyframeSnapshotCommand::Operation{
              [self, currentComposition, beforeSnapshots]() {
                const bool applied =
                    applyKeyframePropertySnapshots(currentComposition,
                                                   beforeSnapshots);
                if (!self) {
                  return applied;
                }
                ArtifactLayerSelectionManager *selectionManager = nullptr;
                if (auto *app = ArtifactApplicationManager::instance()) {
                  selectionManager = app->layerSelectionManager();
                }
                self->syncSelectionState(currentComposition, selectionManager,
                                         self->impl_->trackRows_, true);
                return applied;
              }}), currentComposition, beforeSnapshots)) {
            event->accept();
            return;
          }
        }

        ArtifactLayerSelectionManager *selectionManager = nullptr;
        if (auto *app = ArtifactApplicationManager::instance()) {
          selectionManager = app->layerSelectionManager();
        }
        syncSelectionState(currentComposition, selectionManager, impl_->trackRows_,
                           true);
        timelineDebugMessage(
            QStringLiteral("Cleaned %1 %2")
                .arg(removedCount)
                .arg(formatKeyframeNoun(removedCount)));
        update();
      }
    }
    event->accept();
    return;
  }
  if (key == Qt::Key_D && (event->modifiers() & Qt::ControlModifier)) {
    if (duplicateSelectedKeyframeMarkersAtCurrentFrame()) {
      event->accept();
      return;
    }
    QWidget::keyPressEvent(event);
    return;
  }
  if (key == Qt::Key_X && (event->modifiers() & Qt::ControlModifier)) {
    if (triggerTimelineShortcut(this, Qt::Key_C, Qt::ControlModifier) &&
        deleteSelectedKeyframeMarkers()) {
      event->accept();
      return;
    }
    QWidget::keyPressEvent(event);
    return;
  }
  if (key != Qt::Key_Left && key != Qt::Key_Right) {
    QWidget::keyPressEvent(event);
    return;
  }

  const qint64 stepFrames = (event->modifiers() & Qt::ShiftModifier) ? 10 : 1;
  const qint64 deltaFrames = (key == Qt::Key_Left) ? -stepFrames : stepFrames;
  if (deltaFrames == 0) {
    event->ignore();
    return;
  }

  struct MoveRequest {
    LayerID layerId;
    QString propertyPath;
    qint64 fromFrame = -1;
    qint64 toFrame = -1;
    QString oldKey;
    QString newKey;
  };

  QVector<MoveRequest> requests;
  requests.reserve(selectedIndices.size());
  // locked layer の keyframe は nudge 対象から除外する（Phase 4: 境界安全性）。
  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  for (const int idx : selectedIndices) {
    if (idx < 0 || idx >= impl_->keyframeMarkers_.size()) {
      continue;
    }
    const auto &marker = impl_->keyframeMarkers_[idx];
    // レイヤーが locked ならスキップ。
    if (composition) {
      const auto layer = composition->layerById(marker.layerId);
      if (layer && layer->isLocked()) {
        continue;
      }
    }
    const qint64 fromFrame = static_cast<qint64>(
        std::llround(std::clamp(marker.frame, 0.0,
                                std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)))));
    const qint64 toFrame =
        std::clamp(fromFrame + deltaFrames, qint64(0),
                   static_cast<qint64>(
                       std::llround(std::max<double>(0.0, static_cast<double>(impl_->durationFrames_ - 1.0)))));
    if (fromFrame == toFrame) {
      continue;
    }

    MoveRequest request;
    request.layerId = marker.layerId;
    request.propertyPath = marker.propertyPath;
    request.fromFrame = fromFrame;
    request.toFrame = toFrame;
    request.oldKey =
        keyframeSelectionKey(marker.layerId, marker.propertyPath, fromFrame);
    request.newKey =
        keyframeSelectionKey(marker.layerId, marker.propertyPath, toFrame);
    requests.push_back(std::move(request));
  }

  if (requests.isEmpty()) {
    event->accept();
    return;
  }

  QSet<QString> nextSelectedKeys = impl_->selectedMarkerKeys_;
  for (const auto &request : requests) {
    nextSelectedKeys.remove(request.oldKey);
    nextSelectedKeys.insert(request.newKey);
  }

  applyMarkerSelectionSet(impl_->keyframeMarkers_, impl_->selectedMarkerKeys_,
                          nextSelectedKeys);
  impl_->rebuildMarkerCaches();
  keyframeSelectionChanged(impl_->selectedMarkerKeys_.size());
  for (const auto &request : requests) {
    keyframeMoveRequested(request.layerId, request.propertyPath,
                                 request.fromFrame, request.toFrame);
  }
  timelineDebugMessage(
      QStringLiteral("Moved %1 %3 by %2 %4%5")
          .arg(requests.size())
          .arg(deltaFrames)
          .arg(formatKeyframeNoun(requests.size()))
          .arg(formatFrameUnit(static_cast<qint64>(std::llround(deltaFrames))))
          .arg((event->modifiers() & Qt::AltModifier)
                   ? QStringLiteral(" (snap override)")
                   : QString()));
  update();
  event->accept();
}

void ArtifactTimelineTrackPainterView::focusInEvent(QFocusEvent* event) {
  QWidget::focusInEvent(event);
  if (auto* input = ArtifactCore::InputOperator::instance()) {
    input->setActiveContext(QStringLiteral("Panel.Timeline.Right"));
  }
}

void ArtifactTimelineTrackPainterView::focusOutEvent(QFocusEvent* event) {
  if (auto* input = ArtifactCore::InputOperator::instance()) {
    if (input->activeContext() == QStringLiteral("Panel.Timeline.Right")) {
      input->setActiveContext(QStringLiteral("Global"));
    }
  }
  QWidget::focusOutEvent(event);
}

void ArtifactTimelineTrackPainterView::leaveEvent(QEvent *event) {
  QWidget::leaveEvent(event);

  const bool hadHover =
      impl_->hoverClipIndex_ >= 0 || impl_->hoverEdge_ != DragMode::None;
  const bool hadTransitionHover =
      impl_->hoverClipIndex_ >= 0 &&
      impl_->hoverClipIndex_ < impl_->clips_.size() &&
      impl_->clips_[impl_->hoverClipIndex_].kind ==
          TrackClipVisual::Kind::Transition;
  const bool hadMarkerHover = impl_->hoverMarkerIndex_ >= 0;
  const bool hadHoverReadout = impl_->hoverReadoutVisible_;
  impl_->hoverClipIndex_ = -1;
  impl_->hoverEdge_ = DragMode::None;
  impl_->hoverMarkerIndex_ = -1;
  impl_->hoverReadoutVisible_ = false;
  impl_->pendingBackgroundPress_ = false;
  impl_->marqueeSelecting_ = false;
  impl_->marqueeSelectionRect_ = QRect();
  impl_->marqueeAnchorSelectionKeys_.clear();
  impl_->draggingMarker_ = false;
  impl_->dragMarkerIndex_ = -1;
  impl_->dragMarkerTargetFrame_ = 0.0;
  impl_->dragMarkerLastPaintFrame_ = std::numeric_limits<qint64>::min();
  impl_->dragMarkerSnapLabel_.clear();
  impl_->dragMarkerSelectionIndices_.clear();
  impl_->dragMarkerSelectionOrigFrames_.clear();
  impl_->dragAreaIndex_ = -1;
  impl_->dragAreaPart_ = KeyframeAreaHitPart::None;
  impl_->dragAreaSelectionIndices_.clear();
  impl_->dragAreaSelectionOrigFrames_.clear();
  impl_->dragAreaOrigStartFrame_ = 0.0;
  impl_->dragAreaOrigEndFrame_ = 0.0;
  impl_->dragAreaPivotFrame_ = 0.0;
  impl_->dragAreaSnapLabel_.clear();
  impl_->dragAreaValue_.clear();
  impl_->pendingMarkerSingleClick_ = false;
  impl_->pendingMarkerSingleClickKey_.clear();
  impl_->pendingMarkerSingleClickLabel_.clear();
  impl_->pendingMarkerSingleClickFrame_ = 0.0;
  impl_->hoverToolTipText_.clear();
  QToolTip::hideText();

  if (impl_->dragMode_ == DragMode::None) {
    setCursor(Qt::ArrowCursor);
  }

  if (hadHover || hadMarkerHover || hadHoverReadout) {
    update();
  }
  if (hadTransitionHover) {
    touchTimelineVisuals();
  }
  Q_UNUSED(event);
}

void ArtifactTimelineTrackPainterView::dragEnterEvent(
    QDragEnterEvent *event) {
  if (hasAcceptedDroppedAssetUrl(event->mimeData())) {
    event->acceptProposedAction();
    return;
  }
  event->ignore();
}

void ArtifactTimelineTrackPainterView::dragMoveEvent(QDragMoveEvent *event) {
  if (hasAcceptedDroppedAssetUrl(event->mimeData())) {
    event->acceptProposedAction();
    return;
  }
  event->ignore();
}

void ArtifactTimelineTrackPainterView::dragLeaveEvent(
    QDragLeaveEvent *event) {
  event->accept();
}

void ArtifactTimelineTrackPainterView::dropEvent(QDropEvent *event) {
  const QStringList validPaths = collectDroppedAssetPaths(event->mimeData());
  if (validPaths.isEmpty()) {
    event->ignore();
    return;
  }

  enqueueDroppedTimelineAssets(validPaths);
  event->acceptProposedAction();
}

} // namespace Artifact
