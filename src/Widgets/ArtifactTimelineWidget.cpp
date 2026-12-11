module;

#include <QBoxLayout>
#include <QApplication>
#include <QCoreApplication>
#include <QBrush>
#include <QComboBox>
#include <QElapsedTimer>
#include <QFocusEvent>
#include <QFont>
#include <QFileInfo>
#include <QFuture>
#include <QImage>
#include <QImageReader>
#include <QEvent>
#include <QFrame>
#include <QHash>
#include <QIcon>
#include <QLabel>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QMessageBox>
#include <QMetaObject>
#include <QMenu>
#include <QInputDialog>
#include <QDialog>
#include <QSlider>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QJsonDocument>
#include <QSettings>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPalette>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSize>
#include <QSizeF>
#include <QShowEvent>
#include <QSplitter>
#include <QListWidget>
#include <QKeySequence>
#include <QLineF>
#include <QDebug>
#include <QSet>
#include <QShortcut>
#include <QStandardItem>
#include <QStringList>
#include <QToolButton>
#include <QTimer>
#include <QWheelEvent>
#include <QWidget>
#include <QWidgetAction>
#include <QtConcurrent>
#include <QPaintEvent>
#include <QPointer>
#include <QPolygonF>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QStyleOptionViewItem>
#include <QFontMetrics>
#include <QModelIndex>
#include <QStyle>
#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <limits>
#include <cmath>
#include <utility>
#include <vector>
#include <qtmetamacros.h>
#include <wobjectdefs.h>
#include <wobjectimpl.h>

#include "Timeline/TimelinePlayheadDraw.hpp"

module Artifact.Widgets.Timeline;


import Widgets.Utils.CSS;

import Artifact.Layers.Hierarchy.Model;
import Artifact.Widget.WorkAreaControlWidget;

import Artifact.Widgets.LayerPanelWidget;
import Widget.CurveEditor;
import Artifact.Timeline.ScrubBar;
import Artifact.Timeline.KeyBinding;
import Input.Operator;
import Artifact.Timeline.KeyframeModel;
import Artifact.Widgets.Timeline.Label;
import Artifact.Timeline.NavigatorWidget;
import Settings.Accessibility;
import Artifact.Timeline.TrackPainterView;
import Artifact.Widgets.Timeline.DiligentRenderWindow;
import Artifact.Timeline.TimeCodeWidget;
import Artifact.Widgets.Timeline.EasingLab;
import Artifact.Widgets.Timeline.KeyPatternDialog;
import Artifact.Layers.Selection.Manager;
import Panel.DraggableSplitter;
import Artifact.Widgets.Timeline.GlobalSwitches;
import Artifact.Widgets.TimelinePresentation;
import Artifact.Service.ActiveContext;
import Artifact.Service.Project;
import Artifact.Project.Items;
import Artifact.Service.Playback;
import Input.Surface.Manager;
import Artifact.Service.ActiveContext;
import Clipboard.ClipboardManager;
import Event.Bus;
import Artifact.Event.Layer.Selection.Types;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Playback.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Event.Project.Composition.Types;
import Artifact.Event.Timeline.View.Types;
import Artifact.Event.Timeline.Selection.Types;
import Artifact.Event.Timeline.Edit.Types;
import Artifact.Event.Timeline.Playback.Types;
import Artifact.Event.Timeline.CurveEditor.Types;
import Math.Interpolate;
import Artifact.Application.Manager;
import Artifact.Tool.Manager;
import Application.AppSettings;
import Artifact.Composition.Abstract;
import Artifact.Composition.InOutPoints;
import Artifact.Layer.Abstract;
import Artifact.Layer.Audio;
import Artifact.Audio.Waveform;
import Artifact.Layer.Camera;
import Artifact.Layers.Model3D;
import Artifact.Layer.Image;
import Artifact.Layer.Light;
import Artifact.Layer.Particle;
import Artifact.Generator.Particle;
import Artifact.Layer.FormParticle;
import Artifact.Layer.Shape;
import Artifact.Layers.SolidImage;
import Artifact.Layers.GaussianSplat;
import Artifact.Layer.Svg;
import Artifact.Layer.Text;
import Artifact.Layer.Video;
import Codec.Thumbnail.FFmpeg;
import Property.Abstract;
import Animation.Value;
import Artifact.Effect.Abstract;
import Frame.Position;
import Undo.UndoManager;
import Time.Rational;
import Translation.Manager;
import UI.ShortcutBindings;
import Artifact.Audio.ScrubController;
import Utils.Path;
import Utils.String.UniString;

namespace Artifact {

using namespace ArtifactCore;
using namespace ArtifactWidgets;

namespace {
QString tt(const char* key, const char* fallback)
{
  return Artifact::TranslationManager::instance().tr(QString::fromUtf8(key), QString::fromUtf8(fallback));
}

QVector<ArtifactTimelineTrackPainterView::CompositionMarkerVisual>
compositionMarkerVisuals(const ArtifactCompositionPtr& composition) {
  QVector<ArtifactTimelineTrackPainterView::CompositionMarkerVisual> visuals;
  if (!composition) {
    return visuals;
  }
  if (const auto* points = composition->inOutPoints()) {
    for (const auto* marker : points->allMarkers()) {
      if (!marker) {
        continue;
      }
      ArtifactTimelineTrackPainterView::CompositionMarkerVisual visual;
      visual.frame = marker->position().framePosition();
      if (!std::isfinite(visual.frame)) {
        continue;
      }
      visual.comment = marker->comment();
      visual.color = marker->color();
      visual.chapter = marker->type() == MarkerType::Chapter;
      visuals.push_back(std::move(visual));
    }
  }
  return visuals;
}

void shiftAnimatableLayerKeyframes(const ArtifactCompositionPtr& composition,
                                   const ArtifactAbstractLayerPtr& layer,
                                   const qint64 frameDelta);

void styleTimelineToolButton(QToolButton* button)
{
  if (!button) {
    return;
  }
  button->setAutoRaise(true);
  button->setCursor(Qt::PointingHandCursor);
  if (!button->text().isEmpty()) {
    button->setAccessibleName(button->text());
    button->setAccessibleDescription(button->toolTip());
  }
  button->setMinimumHeight(Artifact::Accessibility::scaledSize(24));
  button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  QFont font = button->font();
  font.setPixelSize(Artifact::Accessibility::scaledSize(13));
  if (Artifact::Accessibility::preferHighContrastHints()) {
    font.setBold(true);
  }
  button->setFont(font);
  const auto& theme = ArtifactCore::currentDCCTheme();
  QPalette pal = button->palette();
  const QColor accessibleText =
      Artifact::Accessibility::adjustColorForDeficiency(QColor(theme.textColor));
  pal.setColor(QPalette::ButtonText, accessibleText);
  pal.setColor(QPalette::WindowText, accessibleText);
  button->setPalette(pal);
}

void setTimelineStudioToolIcon(QToolButton* button, const QString& iconName)
{
  if (!button) {
    return;
  }
  button->setIcon(QIcon(ArtifactCore::resolveIconPath(
      QStringLiteral("Studio/%1.svg").arg(iconName))));
  const int iconSize = Accessibility::scaledSize(18);
  button->setIconSize(QSize(iconSize, iconSize));
  button->setToolButtonStyle(Qt::ToolButtonIconOnly);
  button->setText(QString{});
}

ArtifactCore::AbstractPropertyPtr findLayerPropertyByPath(
    const ArtifactAbstractLayerPtr& layer, const QString& propertyPath);

constexpr double kTimelineRowHeight = 28.0;
static double timelineRowHeight() {
    return static_cast<double>(Accessibility::scaledSize(static_cast<int>(kTimelineRowHeight)));
}
constexpr int kTimelineTopRowHeight = 16; // aligns with right ruler row
constexpr int kTimelineHeaderRowHeight =
    56; // adopted normal-timeline toolbar height
constexpr int kTimelineWorkAreaRowHeight = 26;
constexpr int kDefaultTimelineFrames = 300;
inline double timelineFrameMax(const double duration) {
  return std::max(0.0, duration - 1.0);
}
inline int64_t timelineCompositionFrameCount(const ArtifactCompositionPtr &comp,
                                             const int64_t fallbackFrames) {
  if (!comp) {
    return std::max<int64_t>(1, fallbackFrames);
  }
  return std::max<int64_t>(1, comp->frameRange().duration());
}
inline int wheelScrollDelta(const QWheelEvent *event, const bool horizontal) {
  if (!event) {
    return 0;
  }

  const QPoint pixelDelta = event->pixelDelta();
  if (!pixelDelta.isNull()) {
    return horizontal ? pixelDelta.x() : pixelDelta.y();
  }

  const QPoint angleDelta = event->angleDelta();
  return horizontal ? angleDelta.x() : angleDelta.y();
}

bool timelineAllowOverscroll() {
  if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
    return settings->timelineAllowOverscroll();
  }
  return false;
}

double timelineOverscrollPaddingPx(const QWidget *widget) {
  const double widthHint = widget ? static_cast<double>(widget->width()) : 640.0;
  return std::clamp(std::max(96.0, widthHint * 0.25), 96.0, 320.0);
}

double safeTimelineFrameRate(const double raw, const double fallback = 1.0)
{
  if (!std::isfinite(raw) || raw <= 0.0) {
    return fallback;
  }
  return std::clamp(raw, 1.0, 10000.0);
}

double timelineFrameRateFallback(const ArtifactCompositionPtr& composition)
{
  if (composition) {
    return safeTimelineFrameRate(
        static_cast<double>(composition->frameRate().framerate()));
  }
  if (auto* playback = ArtifactPlaybackService::instance()) {
    return safeTimelineFrameRate(
        static_cast<double>(playback->frameRate().framerate()));
  }
  return 1.0;
}

int64_t timelineFrameRateScale(const ArtifactCompositionPtr& composition)
{
  return std::max<int64_t>(1, static_cast<int64_t>(std::llround(
      timelineFrameRateFallback(composition))));
}

double clampTimelineHorizontalOffset(const ArtifactTimelineTrackPainterView *trackView,
                                     const double offset) {
  if (!trackView) {
    return std::max(0.0, offset);
  }
  const double maxOffset = std::max(
      0.0, trackView->durationFrames() * std::max(0.001, trackView->pixelsPerFrame()) -
               static_cast<double>(std::max(1, trackView->width())));
  if (timelineAllowOverscroll()) {
    const double pad = timelineOverscrollPaddingPx(trackView);
    return std::clamp(offset, -pad, maxOffset + pad);
  }
  return std::clamp(offset, 0.0, maxOffset);
}

inline int
layerInsertionIndexForTrackDrop(const QVector<LayerID> &trackLayerIds,
                                const LayerID &draggedLayerId,
                                const int trackIndex) {
  int targetLayerIndex = 0;
  const int trackCount = static_cast<int>(trackLayerIds.size());
  const int upperBound = std::clamp<int>(trackIndex, 0, trackCount);
  for (int i = 0; i < upperBound; ++i) {
    const auto &candidate = trackLayerIds[i];
    if (candidate.isNil() || candidate == draggedLayerId) {
      continue;
    }
    ++targetLayerIndex;
  }
  return targetLayerIndex;
}

struct TimelineCacheVisuals {
  std::vector<bool> readyFrames;
  std::vector<bool> failedFrames;
  std::vector<bool> onDiskFrames;
};

TimelineCacheVisuals buildTimelineCacheVisuals(ArtifactPlaybackService *playback) {
  TimelineCacheVisuals visuals;
  if (!playback) {
    return visuals;
  }

  const auto readyBitmap = playback->ramPreviewCacheBitmap();
  const int64_t frameCount = static_cast<int64_t>(readyBitmap.size());
  visuals.readyFrames = readyBitmap;
  visuals.failedFrames.assign(readyBitmap.size(), false);
  visuals.onDiskFrames.assign(readyBitmap.size(), false);

  for (int64_t frame = 0; frame < frameCount; ++frame) {
    const auto state = playback->ramPreviewFrameState(frame);
    visuals.failedFrames[static_cast<size_t>(frame)] = state.failed;
    visuals.onDiskFrames[static_cast<size_t>(frame)] = state.onDisk;
    if (!visuals.readyFrames[static_cast<size_t>(frame)]) {
      visuals.readyFrames[static_cast<size_t>(frame)] = state.playable;
    }
  }

  return visuals;
}

QColor layerTimelineColor(const ArtifactAbstractLayerPtr& layer)
{
  if (!layer) {
    return QColor(94, 124, 189);
  }
  const auto* raw = layer.get();
  if (dynamic_cast<const ArtifactVideoLayer*>(raw)) {
    return QColor(79, 142, 230);
  }
  if (dynamic_cast<const ArtifactAudioLayer*>(raw)) {
    return QColor(86, 180, 120);
  }
  if (dynamic_cast<const ArtifactTextLayer*>(raw)) {
    return QColor(165, 108, 255);
  }
  if (dynamic_cast<const ArtifactShapeLayer*>(raw) ||
      dynamic_cast<const ArtifactSvgLayer*>(raw)) {
    return QColor(146, 106, 235);
  }
  if (dynamic_cast<const ArtifactImageLayer*>(raw)) {
    return QColor(84, 163, 255);
  }
  if (dynamic_cast<const ArtifactSolidImageLayer*>(raw) ||
      dynamic_cast<const ArtifactGaussianSplatLayer*>(raw)) {
    return QColor(255, 145, 86);
  }
  if (dynamic_cast<const ArtifactCameraLayer*>(raw)) {
    return QColor(255, 193, 79);
  }
  if (dynamic_cast<const ArtifactLightLayer*>(raw)) {
    return QColor(255, 221, 102);
  }
  if (dynamic_cast<const ArtifactParticleLayer*>(raw)) {
    return QColor(255, 110, 180);
  }
  if (dynamic_cast<const ArtifactFormParticleLayer*>(raw)) {
    return QColor(255, 110, 180);
  }
  return QColor(94, 124, 189);
}

QString formatSelectedKeyframeSummary(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> &markers,
    const qint64 currentFrame) {
  if (markers.isEmpty()) {
    return QStringLiteral("goal: inspect keyframes | now: none | warning: lane empty | next: add/remove at playhead");
  }

  qint64 minFrame = std::numeric_limits<qint64>::max();
  qint64 maxFrame = std::numeric_limits<qint64>::min();
  qint64 nearestFrame = -1;
  qint64 nearestDelta = std::numeric_limits<qint64>::max();
  QSet<QString> propertyLabels;
  QStringList sampleLabels;
  bool hitsCurrentFrame = false;
  for (const auto &marker : markers) {
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    minFrame = std::min(minFrame, frame);
    maxFrame = std::max(maxFrame, frame);
    const QString displayLabel =
        marker.label.isEmpty()
            ? ArtifactTimelineKeyframeModel::displayLabelForPropertyPath(
                  marker.propertyPath)
            : marker.label;
    hitsCurrentFrame |= (frame == currentFrame);
    const qint64 delta = std::llabs(frame - currentFrame);
    if (delta < nearestDelta) {
      nearestDelta = delta;
      nearestFrame = frame;
    }
    propertyLabels.insert(displayLabel);
    if (sampleLabels.size() < 3 && !sampleLabels.contains(displayLabel)) {
      sampleLabels.push_back(displayLabel);
    }
  }

  const QString propertyText =
      propertyLabels.size() == 1
          ? QStringLiteral("%1").arg(*propertyLabels.begin())
          : QStringLiteral("%1 props").arg(propertyLabels.size());

  const QString frameText =
      minFrame == maxFrame ? QStringLiteral("F%1").arg(minFrame)
                           : QStringLiteral("F%1-F%2").arg(minFrame).arg(maxFrame);
  QString previewText;
  if (!sampleLabels.isEmpty()) {
    previewText = QStringLiteral("%1")
                      .arg(sampleLabels.join(QStringLiteral(", ")));
    if (propertyLabels.size() > sampleLabels.size()) {
      previewText += QStringLiteral(" (+%1 more)")
                         .arg(propertyLabels.size() - sampleLabels.size());
    }
  }
  const QString nowText =
      QStringLiteral("keys=%1 prop=%2 frame=%3 current=%4 state=%5")
          .arg(markers.size())
          .arg(propertyText)
          .arg(frameText)
          .arg(hitsCurrentFrame ? QStringLiteral("yes") : QStringLiteral("no"))
          .arg(hitsCurrentFrame ? QStringLiteral("selected+current")
                                : QStringLiteral("selected"));
  const QString warningText =
      hitsCurrentFrame ? QStringLiteral("at current frame")
                       : QStringLiteral("off current frame");
  const QString nextText =
      markers.size() == 1 ? QStringLiteral("add one more")
                          : QStringLiteral("narrow selection");
  const QString proximityText =
      nearestFrame >= 0
          ? (nearestDelta == 0
                 ? QStringLiteral("nearest=current")
                 : QStringLiteral("nearest=F%1 (%2)")
                       .arg(nearestFrame)
                       .arg(QString::number(nearestFrame - currentFrame)))
          : QStringLiteral("nearest=none");
  return QStringLiteral("goal: keep keyframes readable | now: %1 | warning: %2 | next: %3 | %4%5")
      .arg(nowText)
      .arg(warningText)
      .arg(nextText)
      .arg(proximityText)
      .arg(previewText.isEmpty() ? QString() : QStringLiteral(" | %1").arg(previewText));
}

QString formatHoveredKeyframeSummary(
    const ArtifactTimelineTrackPainterView::KeyframeMarkerVisual &marker,
    const qint64 currentFrame) {
  if (marker.trackIndex < 0) {
    return QString();
  }

  const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
  const QString displayLabel =
      marker.label.isEmpty()
          ? ArtifactTimelineKeyframeModel::displayLabelForPropertyPath(
                marker.propertyPath)
          : marker.label;
  const QString relationText =
      frame == currentFrame ? QStringLiteral("current") : QStringLiteral("hover");
  return QStringLiteral("%1 @ F%2 (%3)")
      .arg(displayLabel)
      .arg(frame)
      .arg(relationText);
}

struct CachedAudioWaveform {
  QString signature;
  QVector<float> peaks;
  QVector<float> rms;
};

class CurveChannelDelegate final : public QStyledItemDelegate {
public:
  explicit CurveChannelDelegate(QObject* parent) : QStyledItemDelegate(parent) {}

  void paint(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex& index) const override {
    painter->save();
    painter->setFont(option.font);
    const QRect row = option.rect;
    const bool selected = option.state & QStyle::State_Selected;
    painter->fillRect(row, selected ? QColor(30, 51, 73) : QColor(27, 29, 31));
    painter->setPen(QColor(47, 49, 52));
    painter->drawLine(row.bottomLeft(), row.bottomRight());
    const QString fullName = index.data(Qt::UserRole + 1).toString();
    if (fullName.isEmpty()) {
      painter->setPen(QColor(149, 155, 162));
      painter->drawText(row.adjusted(16, 0, -16, 0),
                        Qt::AlignLeft | Qt::AlignVCenter,
                        index.data(Qt::DisplayRole).toString());
      painter->restore();
      return;
    }
    const QColor color = index.data(Qt::ForegroundRole).value<QBrush>().color();
    if (selected) painter->fillRect(QRect(row.left(), row.top(), 2, row.height()),
                                     QColor(70, 184, 237));
    const int swatchSize = Accessibility::scaledSize(12);
    painter->fillRect(QRect(row.left() + 18, row.center().y() - swatchSize / 2,
                           swatchSize, swatchSize), color);
    const int separator = fullName.indexOf(QStringLiteral(" / "));
    const QString channel = separator >= 0 ? fullName.mid(separator + 3) : fullName;
    const QString layer = separator >= 0 ? fullName.left(separator) : QString();
    const QRect textRect = row.adjusted(42, 0, -12, 0);
    painter->setPen(QColor(226, 229, 233));
    painter->drawText(textRect.adjusted(0, 4, 0, -row.height() / 2),
                      Qt::AlignVCenter | Qt::AlignLeft,
                      option.fontMetrics.elidedText(channel, Qt::ElideRight,
                                                    textRect.width()));
    QFont detailFont = option.font;
    detailFont.setPointSizeF(std::max(8.0, detailFont.pointSizeF() - 1.0));
    painter->setFont(detailFont);
    painter->setPen(QColor(137, 145, 154));
    painter->drawText(textRect.adjusted(0, row.height() / 2, 0, -3),
                      Qt::AlignVCenter | Qt::AlignLeft,
                      QFontMetrics(detailFont).elidedText(layer, Qt::ElideRight,
                                                         textRect.width()));
    if (option.state & QStyle::State_HasFocus) {
      painter->setPen(QPen(QColor(143, 184, 210), 1, Qt::DotLine));
      painter->setBrush(Qt::NoBrush);
      painter->drawRect(row.adjusted(3, 3, -4, -4));
    }
    painter->restore();
  }
};

class TimelineToolCallbackButton final : public QToolButton {
public:
  using Callback = std::function<void()>;

  explicit TimelineToolCallbackButton(QWidget *parent = nullptr)
      : QToolButton(parent) {}

  void setCallback(Callback callback) { callback_ = std::move(callback); }

protected:
  void paintEvent(QPaintEvent *event) override {
    if (property("timelineTransportButton").toBool()) {
      QPainter painter(this);
      if (underMouse() || isDown())
        painter.fillRect(rect(), QColor(48, 55, 61));
      const QSize extent = iconSize();
      icon().paint(&painter,
                   QRect((width() - extent.width()) / 2,
                         (height() - extent.height()) / 2,
                         extent.width(), extent.height()),
                   Qt::AlignCenter,
                   isEnabled() ? QIcon::Normal : QIcon::Disabled);
      if (hasFocus()) {
        painter.setPen(QPen(QColor(168, 218, 241), 1, Qt::DotLine));
        painter.drawRect(rect().adjusted(2, 2, -3, -3));
      }
      return;
    }
    if (!property("timelineModeSegment").toBool()) {
      QToolButton::paintEvent(event);
      return;
    }
    QPainter painter(this);
    const bool active = isChecked();
    painter.fillRect(rect(), active ? QColor(35, 62, 85) : QColor(35, 39, 43));
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(active ? QColor(61, 184, 234) : QColor(78, 90, 100), 1.0));
    // Keep the complete stroke inside the widget, including the top/left edges.
    painter.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
    painter.setPen(isEnabled() ? QColor(221, 227, 232) : QColor(126, 136, 144));
    painter.drawText(rect(), Qt::AlignCenter, text());
    if (hasFocus()) {
      painter.setPen(QPen(QColor(168, 218, 241), 1, Qt::DotLine));
      painter.drawRect(rect().adjusted(3, 3, -4, -4));
    }
  }

  void nextCheckState() override {
    QToolButton::nextCheckState();
    if (isEnabled() && callback_) {
      callback_();
    }
  }

private:
  Callback callback_;
};

class TimelineSecondsSlider final : public QSlider {
public:
  explicit TimelineSecondsSlider(QWidget* parent)
      : QSlider(Qt::Horizontal, parent) {}

  std::function<void(int)> onValue;

protected:
  void sliderChange(SliderChange change) override {
    QSlider::sliderChange(change);
    if (change == SliderValueChange && onValue) onValue(value());
  }
};

class MultiCompositionTrackView final : public QGraphicsView {
public:
  using QGraphicsView::QGraphicsView;
  std::function<void(double)> moveSelected;
  std::function<void(double)> seek;
  void cancelInteraction() {
    cancelDrag();
    scrubbing_ = false;
  }

protected:
  void mousePressEvent(QMouseEvent* event) override {
    if (draggingKey_ || scrubbing_) {
      event->accept();
      return;
    }
    const QPoint point = event->position().toPoint();
    press_ = mapToScene(point);
    auto* item = itemAt(point);
    draggingKey_ = event->button() == Qt::LeftButton && item &&
                   item->data(0).isValid() && event->modifiers() == Qt::NoModifier;
    if (draggingKey_) {
      setFocus(Qt::MouseFocusReason);
      if (!item->isSelected()) {
        scene()->clearSelection();
        item->setSelected(true);
      }
      for (auto* selected : scene()->selectedItems()) {
        if (selected->data(0).isValid()) dragItems_.push_back({selected, selected->pos()});
      }
      event->accept();
      return;
    }
    if (event->button() == Qt::LeftButton && press_.y() < 24 && seek) {
      scrubbing_ = true;
      seek(press_.x());
      return;
    }
    QGraphicsView::mousePressEvent(event);
  }

  void mouseMoveEvent(QMouseEvent* event) override {
    if (draggingKey_) {
      const double delta = mapToScene(event->position().toPoint()).x() - press_.x();
      for (const auto& item : dragItems_) {
        item.marker->setPos(item.origin.x() + delta, item.origin.y());
      }
      return;
    }
    if (scrubbing_ && seek) {
      seek(mapToScene(event->position().toPoint()).x());
      return;
    }
    QGraphicsView::mouseMoveEvent(event);
  }

  void mouseReleaseEvent(QMouseEvent* event) override {
    if (event->button() != Qt::LeftButton) {
      QGraphicsView::mouseReleaseEvent(event);
      return;
    }
    if (std::exchange(scrubbing_, false)) return;
    if (draggingKey_) {
      const double delta = mapToScene(event->position().toPoint()).x() - press_.x();
      cancelDrag();
      if (std::abs(delta) >= 4.0 && moveSelected) moveSelected(delta);
      return;
    }
    QGraphicsView::mouseReleaseEvent(event);
  }

  void keyPressEvent(QKeyEvent* event) override {
    if (draggingKey_ && event->key() == Qt::Key_Escape) {
      cancelDrag();
      event->accept();
      return;
    }
    QGraphicsView::keyPressEvent(event);
  }

  void focusOutEvent(QFocusEvent* event) override {
    cancelInteraction();
    QGraphicsView::focusOutEvent(event);
  }

private:
  struct DragItem {
    QGraphicsItem* marker;
    QPointF origin;
  };

  void cancelDrag() {
    for (const auto& item : dragItems_) item.marker->setPos(item.origin);
    dragItems_.clear();
    draggingKey_ = false;
  }

  QVector<DragItem> dragItems_;
  QPointF press_;
  bool draggingKey_ = false;
  bool scrubbing_ = false;
};

class MultiCompositionKeyframeDialog final : public QDialog {
public:
  using QDialog::QDialog;
  std::function<void(bool)> stepHistory;

protected:
  void keyPressEvent(QKeyEvent* event) override {
    if (stepHistory && (event->matches(QKeySequence::Undo) ||
                        event->matches(QKeySequence::Redo))) {
      stepHistory(event->matches(QKeySequence::Redo));
      event->accept();
      return;
    }
    QDialog::keyPressEvent(event);
  }
};

QString audioWaveformCacheKey(const CompositionID &compositionId,
                              const LayerID &layerId) {
  return QStringLiteral("%1|%2").arg(compositionId.toString(), layerId.toString());
}

QString audioWaveformSignatureForLayer(const ArtifactAbstractLayer &layer,
                                       const double fps) {
  QString signature = QStringLiteral("%1|%2|%3|%4|%5|%6")
                          .arg(layer.className().toQString(),
                               QString::number(layer.inPoint().framePosition()),
                               QString::number(layer.outPoint().framePosition()),
                               QString::number(layer.startTime().framePosition()),
                               QString::number(fps, 'f', 3),
                               layer.hasAudio() ? QStringLiteral("1")
                                                : QStringLiteral("0"));

  if (const auto *audioLayer = dynamic_cast<const ArtifactAudioLayer *>(&layer)) {
    signature += QStringLiteral("|audio:%1:%2:%3:%4")
                     .arg(audioLayer->sourcePath().trimmed(),
                          QString::number(audioLayer->totalFrames()),
                          QString::number(audioLayer->sampleRate()),
                          QString::number(audioLayer->channelCount()));
  } else if (const auto *videoLayer = dynamic_cast<const ArtifactVideoLayer *>(&layer)) {
    const auto &streamInfo = videoLayer->streamInfo();
    signature += QStringLiteral("|video:%1:%2:%3:%4:%5")
                     .arg(videoLayer->sourcePath().trimmed(),
                          QString::number(streamInfo.duration, 'f', 3),
                          QString::number(streamInfo.audioSampleRate),
                          QString::number(streamInfo.audioChannels),
                          videoLayer->isAudioMuted() ? QStringLiteral("muted")
                                                     : QStringLiteral("audible"));
  }

  return signature;
}

std::optional<CachedAudioWaveform> buildAudioWaveformForLayer(
    ArtifactAbstractLayer &layer,
    const double fps,
    const int waveformBins = 512) {
  if (!layer.hasAudio() || fps <= 0.0) {
    return std::nullopt;
  }

  const int bins = std::clamp(waveformBins, 16, 4096);
  CachedAudioWaveform cached;
  cached.signature = audioWaveformSignatureForLayer(layer, fps);

  if (const auto *audioLayer = dynamic_cast<const ArtifactAudioLayer *>(&layer)) {
    if (!audioLayer->isLoaded() || audioLayer->sourcePath().trimmed().isEmpty() ||
        audioLayer->sampleRate() <= 0 || audioLayer->duration() <= 0.0) {
      return std::nullopt;
    }

    const auto waveform = audioLayer->buildWaveformData(bins);
    if (waveform.peaks.isEmpty()) {
      return std::nullopt;
    }

    cached.peaks = waveform.peaks;
    cached.rms = waveform.rms;
    return cached;
  }

  AudioSegment segment;
  const int64_t clipFrames = std::max<int64_t>(
      1, layer.outPoint().framePosition() - layer.inPoint().framePosition());
  const int sampleRate = 48000;
  const int frameCount = std::max<int>(
      1, static_cast<int>(std::ceil((static_cast<double>(clipFrames) / fps) * sampleRate)));
  if (!layer.getAudio(segment, layer.inPoint(), frameCount, sampleRate) ||
      segment.frameCount() <= 0) {
    return std::nullopt;
  }

  AudioWaveformGenerator generator;
  const auto waveform = generator.generate(segment, bins);
  if (waveform.peaks.isEmpty()) {
    return std::nullopt;
  }

  cached.peaks = waveform.peaks;
  cached.rms = waveform.rms;
  return cached;
}

bool applyTimelineLayerRangeEdit(const CompositionID &compositionId,
                                 const QString &layerIdText,
                                 const double startFrame,
                                 const double durationFrame,
                                 const bool preserveExistingDuration) {
  if (layerIdText.trimmed().isEmpty()) {
    return false;
  }

  auto *svc = ArtifactProjectService::instance();
  if (!svc) {
    return false;
  }

  auto result = svc->findComposition(compositionId);
  if (!result.success) {
    return false;
  }

  ArtifactCompositionPtr comp = result.ptr.lock();
  if (!comp) {
    return false;
  }

  auto layer = comp->layerById(LayerID(layerIdText));
  if (!layer) {
    return false;
  }

  const int64_t oldInPoint = layer->inPoint().framePosition();
  const int64_t oldOutPoint = layer->outPoint().framePosition();
  const int64_t oldStartTime = layer->startTime().framePosition();
  if (layer->isTimingLocked()) {
    return false;
  }
  const int64_t oldDuration = std::max<int64_t>(1, oldOutPoint - oldInPoint);

  const int64_t inPoint =
      std::max<int64_t>(0, static_cast<int64_t>(std::llround(startFrame)));
  const int64_t outPoint = preserveExistingDuration
                               ? std::max<int64_t>(inPoint + 1, inPoint + oldDuration)
                               : std::max<int64_t>(
                                     inPoint + 1,
                                     static_cast<int64_t>(
                                         std::llround(startFrame + durationFrame)));
  const int64_t inPointDelta = inPoint - oldInPoint;

  layer->setInPoint(FramePosition(inPoint));
  layer->setOutPoint(FramePosition(outPoint));

  // Move keeps the source offset stable.
  // Trim-in shifts the source offset by the same amount as the new in-point.
  if (!preserveExistingDuration && inPointDelta != 0) {
    layer->setStartTime(FramePosition(std::max<int64_t>(0, oldStartTime + inPointDelta)));
  }

  // Shift keyframes to follow the layer inPoint move (both Move and Trim modes)
  if (inPointDelta != 0) {
    shiftAnimatableLayerKeyframes(comp, layer, inPointDelta);
  }

  layer->changed();
  
  // layer::changed() でレンダラーとタイムライン Track ビューに通知する。
  ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
      LayerChangedEvent{compositionId.toString(), layerIdText,
                        LayerChangedEvent::ChangeType::Modified});
  return true;
}

bool applyTimelineLayerMove(const CompositionID &compositionId,
                            const QString &layerIdText,
                            const double startFrame,
                            const double durationFrame) {
  return applyTimelineLayerRangeEdit(compositionId, layerIdText, startFrame,
                                     durationFrame, true);
}

bool applyTimelineLayerTrim(const CompositionID &compositionId,
                            const QString &layerIdText,
                            const double startFrame,
                            const double durationFrame) {
  return applyTimelineLayerRangeEdit(compositionId, layerIdText, startFrame,
                                     durationFrame, false);
}

ArtifactCompositionPtr
safeCompositionLookup(const CompositionID &id) {
  if (id.isNil())
    return nullptr;
  auto *service = ArtifactProjectService::instance();
  if (!service)
    return nullptr;
  auto result = service->findComposition(id);
  if (!result.success)
    return nullptr;
  return result.ptr.lock();
}

QVector<ArtifactAbstractLayerPtr> selectedTimelineLayers(
    ArtifactLayerSelectionManager *selectionManager)
{
  QVector<ArtifactAbstractLayerPtr> layers;
  if (!selectionManager) {
    return layers;
  }

  QSet<ArtifactAbstractLayerPtr> selected = selectionManager->selectedLayers();
  const auto current = selectionManager->currentLayer();

  if (selected.isEmpty()) {
    if (current) {
      layers.push_back(current);
    }
    return layers;
  }

  if (selected.size() == 1) {
    layers.push_back(*selected.begin());
    return layers;
  }

  if (current && selected.contains(current)) {
    layers.push_back(current);
  }

  for (const auto& layer : selected) {
    if (!layer || (current && layer == current)) {
      continue;
    }
    layers.push_back(layer);
  }

  std::sort(layers.begin(), layers.end(),
            [](const ArtifactAbstractLayerPtr& lhs,
               const ArtifactAbstractLayerPtr& rhs) {
              if (!lhs || !rhs) {
                return static_cast<bool>(lhs) && !static_cast<bool>(rhs);
              }
              const int nameCompare =
                  lhs->layerName().compare(rhs->layerName(), Qt::CaseInsensitive);
              if (nameCompare != 0) {
                return nameCompare < 0;
              }
              return lhs->id().toString() < rhs->id().toString();
            });
  return layers;
}

QString keyframeSelectionKey(const LayerID& layerId,
                             const QString& propertyPath,
                             const qint64 frame)
{
  return QStringLiteral("%1|%2|%3")
      .arg(layerId.toString(), propertyPath, QString::number(frame));
}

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

QVector<KeyframePropertySnapshot> captureKeyframePropertySnapshots(
    const ArtifactCompositionPtr& composition,
    const QVector<KeyframePropertyRef>& refs);
bool timelinePropertyAllowedByKeyingSet(const QString& propertyName);

struct InterpolationChangeRecord {
  ArtifactAbstractLayerWeak layer;
  QString propertyPath;
  RationalTime time;
  ArtifactCore::KeyFrame before;
  ArtifactCore::KeyFrame after;
};

struct KeyPatternTarget {
  ArtifactAbstractLayerPtr layer;
  LayerID layerId;
  QString propertyPath;
};

struct CurveTrackBinding {
  LayerID layerId;
  QString propertyPath;
};

QVector<KeyframePropertyRef> collectCurveEditorPropertyRefs(
    const QVector<CurveTrackBinding>& bindings)
{
  QVector<KeyframePropertyRef> refs;
  QSet<QString> seen;
  for (const auto& binding : bindings) {
    if (binding.layerId.isNil() || binding.propertyPath.trimmed().isEmpty()) {
      continue;
    }
    const QString key =
        QStringLiteral("%1|%2").arg(binding.layerId.toString(), binding.propertyPath);
    if (seen.contains(key)) {
      continue;
    }
    seen.insert(key);
    refs.push_back({binding.layerId, binding.propertyPath});
  }
  return refs;
}

QVector<KeyframePropertySnapshot> captureCurveEditorPropertySnapshots(
    const ArtifactCompositionPtr& composition,
    const QVector<CurveTrackBinding>& bindings)
{
  return captureKeyframePropertySnapshots(
      composition, collectCurveEditorPropertyRefs(bindings));
}

bool sameCurveEditorSnapshots(const QVector<KeyframePropertySnapshot>& lhs,
                              const QVector<KeyframePropertySnapshot>& rhs)
{
  if (lhs.size() != rhs.size()) {
    return false;
  }
  for (int i = 0; i < lhs.size(); ++i) {
    if (lhs[i].layerId != rhs[i].layerId ||
        lhs[i].propertyPath != rhs[i].propertyPath ||
        lhs[i].keyframes.size() != rhs[i].keyframes.size()) {
      return false;
    }
    for (int k = 0; k < lhs[i].keyframes.size(); ++k) {
      const auto& a = lhs[i].keyframes[k];
      const auto& b = rhs[i].keyframes[k];
      if (a.time != b.time || a.value != b.value ||
          a.interpolation != b.interpolation || a.cp1_x != b.cp1_x ||
          a.cp1_y != b.cp1_y || a.cp2_x != b.cp2_x || a.cp2_y != b.cp2_y ||
          a.roving != b.roving || a.anchor != b.anchor ||
          a.colorLabel != b.colorLabel) {
        return false;
      }
    }
  }
  return true;
}

QSet<QString> keyframeSelectionKeysFromMarkers(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& markers)
{
  QSet<QString> keys;
  for (const auto& marker : markers) {
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    keys.insert(keyframeSelectionKey(marker.layerId, marker.propertyPath, frame));
  }
  return keys;
}

QVector<KeyframePropertyRef> collectAnimatablePropertyRefs(
    const QVector<ArtifactAbstractLayerPtr>& layers)
{
  QVector<KeyframePropertyRef> refs;
  QSet<QString> seen;
  for (const auto& layer : layers) {
    if (!layer) {
      continue;
    }
    const auto groups = layer->getLayerPropertyGroups();
    for (const auto& group : groups) {
      for (const auto& property : group.sortedProperties()) {
        if (!property || !property->isAnimatable()) {
          continue;
        }
        const QString key = QStringLiteral("%1|%2")
                                .arg(layer->id().toString(), property->getName());
        if (seen.contains(key)) {
          continue;
        }
        seen.insert(key);
        refs.push_back({layer->id(), property->getName()});
      }
    }
  }
  return refs;
}

QVector<KeyframePropertyRef> collectContextualKeyframePropertyRefs(
    const QVector<ArtifactAbstractLayerPtr>& layers,
    const QString& focusedPropertyPath)
{
  const QString trimmedPath = focusedPropertyPath.trimmed();
  if (trimmedPath.isEmpty()) {
    return collectAnimatablePropertyRefs(layers);
  }

  QVector<KeyframePropertyRef> refs;
  QSet<QString> seen;
  for (const auto& layer : layers) {
    if (!layer) {
      continue;
    }
    const auto groups = layer->getLayerPropertyGroups();
    for (const auto& group : groups) {
      for (const auto& property : group.sortedProperties()) {
        if (!property || !property->isAnimatable() ||
            property->getName() != trimmedPath) {
          continue;
        }
        const QString key =
            QStringLiteral("%1|%2").arg(layer->id().toString(), trimmedPath);
        if (seen.contains(key)) {
          continue;
        }
        seen.insert(key);
        refs.push_back({layer->id(), trimmedPath});
      }
    }
  }

  return refs.isEmpty() ? collectAnimatablePropertyRefs(layers) : refs;
}

QVector<KeyframePropertyRef> collectPropertyRefsFromMarkers(
    const ArtifactCompositionPtr& composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& markers)
{
  QVector<KeyframePropertyRef> refs;
  if (!composition) {
    return refs;
  }

  QSet<QString> seen;
  for (const auto& marker : markers) {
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

QVector<KeyframePropertyRef> collectPropertyRefsFromClipboardRecords(
    const ArtifactCompositionPtr& composition,
    const QVector<ArtifactAbstractLayerPtr>& layers,
    const QJsonArray& records)
{
  QVector<KeyframePropertyRef> refs;
  if (!composition || layers.isEmpty() || records.isEmpty()) {
    return refs;
  }

  QSet<QString> propertyPaths;
  for (const auto& value : records) {
    if (!value.isObject()) {
      continue;
    }
    const QString propertyPath =
        value.toObject().value(QStringLiteral("propertyPath")).toString().trimmed();
    if (propertyPath.isEmpty()) {
      continue;
    }
    propertyPaths.insert(propertyPath);
  }

  if (propertyPaths.isEmpty()) {
    return refs;
  }

  QSet<QString> seen;
  for (const auto& layer : layers) {
    if (!layer) {
      continue;
    }
    for (const auto& propertyPath : propertyPaths) {
      const QString key =
          QStringLiteral("%1|%2").arg(layer->id().toString(), propertyPath);
      if (seen.contains(key)) {
        continue;
      }
      seen.insert(key);
      refs.push_back({layer->id(), propertyPath});
    }
  }
  return refs;
}

QVector<KeyPatternTarget> collectKeyPatternTargets(
    const QVector<ArtifactAbstractLayerPtr>& layers, const QString& propertyPath)
{
  QVector<KeyPatternTarget> targets;
  const QString trimmedPath = propertyPath.trimmed();
  if (layers.isEmpty() || trimmedPath.isEmpty()) {
    return targets;
  }

  for (const auto& layer : layers) {
    if (!layer) {
      continue;
    }
    targets.push_back({layer, layer->id(), trimmedPath});
  }

  return targets;
}

QVector<KeyframePropertySnapshot> captureKeyframePropertySnapshots(
    const ArtifactCompositionPtr& composition,
    const QVector<KeyframePropertyRef>& refs);

bool applyKeyframePropertySnapshots(const ArtifactCompositionPtr& composition,
                                    const QVector<KeyframePropertySnapshot>& snapshots);

bool selectedMarkersFormFlatArea(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& allMarkers,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& selectedMarkers)
{
  if (selectedMarkers.size() != 2) {
    return false;
  }
  const auto& start = selectedMarkers[0];
  const auto& end = selectedMarkers[1];
  if (start.layerId != end.layerId || start.propertyPath != end.propertyPath) {
    return false;
  }
  if (start.value.isValid() && end.value.isValid() && start.value != end.value) {
    return false;
  }

  QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> laneMarkers;
  for (const auto& marker : allMarkers) {
    if (marker.layerId == start.layerId &&
        marker.propertyPath == start.propertyPath) {
      laneMarkers.push_back(marker);
    }
  }
  if (laneMarkers.size() < 2) {
    return false;
  }

  std::sort(laneMarkers.begin(), laneMarkers.end(),
            [](const auto& lhs, const auto& rhs) { return lhs.frame < rhs.frame; });
  const qint64 startFrame = static_cast<qint64>(std::llround(start.frame));
  const qint64 endFrame = static_cast<qint64>(std::llround(end.frame));
  for (int i = 0; i + 1 < laneMarkers.size(); ++i) {
    const qint64 laneStart = static_cast<qint64>(std::llround(laneMarkers[i].frame));
    const qint64 laneEnd = static_cast<qint64>(std::llround(laneMarkers[i + 1].frame));
    if (laneStart == startFrame && laneEnd == endFrame) {
      if (laneMarkers[i].value.isValid() && laneMarkers[i + 1].value.isValid() &&
          laneMarkers[i].value != laneMarkers[i + 1].value) {
        return false;
      }
      return true;
    }
  }
  return false;
}

std::optional<std::pair<LayerID, QString>> selectedAreaContext(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& allMarkers,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& selectedMarkers)
{
  if (!selectedMarkersFormFlatArea(allMarkers, selectedMarkers)) {
    return std::nullopt;
  }

  const auto& marker = selectedMarkers.front();
  if (marker.layerId.isNil()) {
    return std::nullopt;
  }

  const QString propertyPath = marker.propertyPath.trimmed();
  if (propertyPath.isEmpty()) {
    return std::nullopt;
  }

  return std::make_pair(marker.layerId, propertyPath);
}

QString selectedPropertyPathForKeyPattern(
    const ArtifactLayerTimelinePanelWrapper *layerTimelinePanel,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& allMarkers,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& selectedMarkers)
{
  if (const auto areaContext = selectedAreaContext(allMarkers, selectedMarkers)) {
    return areaContext->second;
  }
  if (layerTimelinePanel) {
    return layerTimelinePanel->currentPropertyPath().trimmed();
  }
  return {};
}

QString selectedAreaSummaryText(
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& selectedMarkers)
{
  if (selectedMarkers.size() != 2) {
    return {};
  }
  const auto startFrame =
      static_cast<qint64>(std::llround(qMin(selectedMarkers[0].frame,
                                            selectedMarkers[1].frame)));
  const auto endFrame =
      static_cast<qint64>(std::llround(std::max(selectedMarkers[0].frame,
                                                selectedMarkers[1].frame)));
  const QString label = ArtifactTimelineKeyframeModel::displayLabelForPropertyPath(
      selectedMarkers.front().propertyPath);
  return QStringLiteral("Area: %1 | F%2-F%3 | Span: %4f")
      .arg(label.isEmpty() ? QStringLiteral("Keyframe Area") : label)
      .arg(startFrame)
      .arg(endFrame)
      .arg(std::max<qint64>(1, endFrame - startFrame));
}

class TimelineKeyframeSnapshotCommand final : public UndoCommand {
public:
  using Operation = std::function<bool()>;

  TimelineKeyframeSnapshotCommand(QString label, Operation redoFunc,
                                  Operation undoFunc)
      : label_(std::move(label)), redoFunc_(std::move(redoFunc)),
        undoFunc_(std::move(undoFunc)) {}

  void undo() override {
    lastOperationSucceeded_ = undoFunc_ && undoFunc_();
  }

  void redo() override {
    lastOperationSucceeded_ = redoFunc_ && redoFunc_();
  }

  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

  QString label() const override { return label_; }

private:
  QString label_;
  Operation redoFunc_;
  Operation undoFunc_;
  bool lastOperationSucceeded_ = false;
};

bool applyKeyPatternToTargets(
    const ArtifactCompositionPtr& composition,
    const QVector<KeyPatternTarget>& targets,
    const ArtifactCore::KeyframePatternRequest& request,
    QString* outMessage = nullptr,
    std::function<void()> afterChange = {})
{
  if (!composition || targets.isEmpty()) {
    if (outMessage) {
      *outMessage = QStringLiteral("No valid key pattern targets were found.");
    }
    return false;
  }

  QVector<KeyframePropertyRef> refs;
  refs.reserve(targets.size());
  for (const auto& target : targets) {
    refs.push_back({target.layerId, target.propertyPath});
  }
  const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);

  const int frameScale = static_cast<int>(timelineFrameRateScale(composition));
  bool appliedAny = false;
  int targetIndex = 0;
  for (const auto& target : targets) {
    if (!target.layer) {
      ++targetIndex;
      continue;
    }
    const auto property = target.layer->getProperty(target.propertyPath);
    if (!property) {
      ++targetIndex;
      continue;
    }

    ArtifactCore::KeyframePatternRequest perTarget = request;
    perTarget.frameScale = frameScale;
    perTarget.selectionIndex = targetIndex;
    perTarget.selectionCount = std::max(1, static_cast<int>(targets.size()));
    perTarget.baseValue = property->getValue();
    if (!perTarget.targetValue.isValid()) {
      bool ok = false;
      const double baseNumeric = perTarget.baseValue.toDouble(&ok);
      if (ok) {
        perTarget.targetValue = baseNumeric + std::max(1.0, perTarget.amplitude);
      } else {
        perTarget.targetValue = perTarget.baseValue;
      }
    }

    const auto generated = ArtifactCore::KeyframePatternGenerator::generate(perTarget);
    if (generated.keyframes.isEmpty()) {
      ++targetIndex;
      continue;
    }

    property->setAnimatable(true);
    property->clearKeyFrames();
    for (const auto& keyframe : generated.keyframes) {
      property->addKeyFrame(keyframe.time, keyframe.value, keyframe.interpolation,
                            keyframe.cp1_x, keyframe.cp1_y, keyframe.cp2_x,
                            keyframe.cp2_y, keyframe.roving);
    }
    target.layer->setDirty();
    target.layer->changed();
    appliedAny = true;
    ++targetIndex;
  }

  if (!appliedAny) {
    if (outMessage) {
      *outMessage = QStringLiteral("No animatable properties were updated.");
    }
    return false;
  }

  bool undoAccepted = true;
  if (auto* mgr = UndoManager::instance()) {
    const auto afterSnapshots = captureKeyframePropertySnapshots(composition, refs);
    undoAccepted = mgr->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
        QStringLiteral("Generate Key Pattern"),
        TimelineKeyframeSnapshotCommand::Operation{
            [composition, afterSnapshots, afterChange]() {
              const bool applied =
                  applyKeyframePropertySnapshots(composition, afterSnapshots);
              if (afterChange) {
                afterChange();
              }
              return applied;
            }},
        TimelineKeyframeSnapshotCommand::Operation{
            [composition, beforeSnapshots, afterChange]() {
              const bool applied =
                  applyKeyframePropertySnapshots(composition, beforeSnapshots);
              if (afterChange) {
                afterChange();
              }
              return applied;
            }}));
    if (!undoAccepted) {
      applyKeyframePropertySnapshots(composition, beforeSnapshots);
    }
  }

  if (afterChange) {
    afterChange();
  }

  if (!undoAccepted) {
    if (outMessage) {
      *outMessage = QStringLiteral("Unable to record the generated key pattern.");
    }
    return false;
  }

  if (outMessage) {
    *outMessage = QStringLiteral("Generated key pattern for %1 target(s).")
                      .arg(static_cast<int>(targets.size()));
  }
  return true;
}

QVector<KeyframePropertySnapshot> captureKeyframePropertySnapshots(
    const ArtifactCompositionPtr& composition,
    const QVector<KeyframePropertyRef>& refs)
{
  QVector<KeyframePropertySnapshot> snapshots;
  if (!composition || refs.isEmpty()) {
    return snapshots;
  }

  QSet<QString> seen;
  for (const auto& ref : refs) {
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

bool applyKeyframePropertySnapshots(const ArtifactCompositionPtr& composition,
                                    const QVector<KeyframePropertySnapshot>& snapshots)
{
  if (!composition || snapshots.isEmpty()) {
    return false;
  }

  for (const auto& snapshot : snapshots) {
    const auto layer = composition->layerById(snapshot.layerId);
    if (!layer || !findLayerPropertyByPath(layer, snapshot.propertyPath)) {
      return false;
    }
  }

  QSet<QString> changedLayerKeys;
  QVector<LayerID> changedLayers;
  for (const auto& snapshot : snapshots) {
    const auto layer = composition->layerById(snapshot.layerId);
    const auto property = findLayerPropertyByPath(layer, snapshot.propertyPath);

    property->clearKeyFrames();
    for (const auto& keyframe : snapshot.keyframes) {
      const int64_t scale = timelineFrameRateScale(composition);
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
    layer->setDirty(LayerDirtyFlag::Property);
    const QString layerKey = layer->id().toString();
    if (!changedLayerKeys.contains(layerKey)) {
      changedLayerKeys.insert(layerKey);
      changedLayers.push_back(layer->id());
    }
  }

  for (const auto& layerId : changedLayers) {
    const auto layer = composition->layerById(layerId);
    if (!layer) return false;
    layer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{composition->id().toString(), layer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
  }
  return true;
}

void shiftAnimatableLayerKeyframes(const ArtifactCompositionPtr& composition,
                                   const ArtifactAbstractLayerPtr& layer,
                                   const qint64 frameDelta)
{
  if (!composition || !layer || frameDelta == 0) {
    return;
  }

  const int64_t frameScale = timelineFrameRateScale(composition);

  for (const auto& group : layer->getLayerPropertyGroups()) {
    for (const auto& property : group.sortedProperties()) {
      if (!property || !property->isAnimatable()) {
        continue;
      }

      const auto keyframes = property->getKeyFrames();
      if (keyframes.empty()) {
        continue;
      }

      property->clearKeyFrames();
      for (const auto& keyframe : keyframes) {
        const int64_t oldFrame = keyframe.time.rescaledTo(frameScale);
        const int64_t newFrame =
            std::max<int64_t>(0, oldFrame + frameDelta);
        const RationalTime shiftedTime(newFrame, frameScale);
        property->addKeyFrame(
            shiftedTime, keyframe.value.isValid() ? keyframe.value : property->getValue(),
            keyframe.interpolation, keyframe.cp1_x, keyframe.cp1_y,
            keyframe.cp2_x, keyframe.cp2_y, keyframe.roving);
        property->setKeyFrameAnchorAt(shiftedTime, keyframe.anchor);
        property->setKeyFrameColorLabelAt(shiftedTime, keyframe.colorLabel);
        property->setKeyFrameSoftAt(shiftedTime, keyframe.soft);
      }
    }
  }
}

struct TimelineLayerStateSnapshot {
  LayerID layerId;
  qint64 inPoint = 0;
  qint64 outPoint = 0;
  qint64 startTime = 0;
  QVector<KeyframePropertySnapshot> keyframes;
};

TimelineLayerStateSnapshot captureTimelineLayerStateSnapshot(
    const ArtifactCompositionPtr& composition,
    const ArtifactAbstractLayerPtr& layer)
{
  TimelineLayerStateSnapshot snapshot;
  if (!composition || !layer) {
    return snapshot;
  }

  snapshot.layerId = layer->id();
  snapshot.inPoint = layer->inPoint().framePosition();
  snapshot.outPoint = layer->outPoint().framePosition();
  snapshot.startTime = layer->startTime().framePosition();

  const QVector<ArtifactAbstractLayerPtr> layers{layer};
  snapshot.keyframes = captureKeyframePropertySnapshots(
      composition, collectAnimatablePropertyRefs(layers));
  return snapshot;
}

QVector<TimelineLayerStateSnapshot> captureTimelineLayerStateSnapshots(
    const ArtifactCompositionPtr& composition,
    const QVector<ArtifactAbstractLayerPtr>& layers)
{
  QVector<TimelineLayerStateSnapshot> snapshots;
  if (!composition || layers.isEmpty()) {
    return snapshots;
  }

  snapshots.reserve(layers.size());
  for (const auto& layer : layers) {
    if (!layer) {
      continue;
    }
    snapshots.push_back(captureTimelineLayerStateSnapshot(composition, layer));
  }
  return snapshots;
}

bool restoreTimelineLayerStateSnapshot(const ArtifactCompositionPtr& composition,
                                       const TimelineLayerStateSnapshot& snapshot)
{
  if (!composition || snapshot.layerId.isNil()) {
    return false;
  }

  const auto layer = composition->layerById(snapshot.layerId);
  if (!layer) {
    return false;
  }
  if (layer->isTimingLocked()) {
    return false;
  }
  for (const auto& keyframe : snapshot.keyframes) {
    if (!findLayerPropertyByPath(layer, keyframe.propertyPath)) {
      return false;
    }
  }

  const int64_t oldInPoint = layer->inPoint().framePosition();
  const int64_t oldOutPoint = layer->outPoint().framePosition();
  const int64_t oldStartTime = layer->startTime().framePosition();
  layer->setInPoint(FramePosition(snapshot.inPoint));
  layer->setOutPoint(FramePosition(snapshot.outPoint));
  layer->setStartTime(FramePosition(snapshot.startTime));
  if (layer->inPoint().framePosition() != snapshot.inPoint ||
      layer->outPoint().framePosition() != snapshot.outPoint ||
      layer->startTime().framePosition() != snapshot.startTime) {
    layer->setInPoint(FramePosition(oldInPoint));
    layer->setOutPoint(FramePosition(oldOutPoint));
    layer->setStartTime(FramePosition(oldStartTime));
    layer->changed();
    return false;
  }

  if (!snapshot.keyframes.isEmpty()) {
    if (applyKeyframePropertySnapshots(composition, snapshot.keyframes)) {
      return true;
    }
    layer->setInPoint(FramePosition(oldInPoint));
    layer->setOutPoint(FramePosition(oldOutPoint));
    layer->setStartTime(FramePosition(oldStartTime));
    layer->changed();
    return false;
  }

  layer->changed();
  ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
      LayerChangedEvent{composition->id().toString(), layer->id().toString(),
                        LayerChangedEvent::ChangeType::Modified});
  return true;
}

bool restoreTimelineLayerStateSnapshots(
    const ArtifactCompositionPtr& composition,
    const QVector<TimelineLayerStateSnapshot>& snapshots)
{
  if (!composition || snapshots.isEmpty()) {
    return false;
  }

  bool restored = true;
  for (const auto& snapshot : snapshots) {
    restored = restoreTimelineLayerStateSnapshot(composition, snapshot) && restored;
  }
  return restored;
}

QVector<ArtifactAbstractLayerPtr> collectRippleLaterLayers(
    const ArtifactCompositionPtr& composition, const LayerID& targetLayerId,
    const qint64 boundaryFrame)
{
  QVector<ArtifactAbstractLayerPtr> layers;
  if (!composition) {
    return layers;
  }

  for (const auto& layer : composition->allLayer()) {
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

bool applyTimelineRippleTrimOut(const CompositionID& compositionId,
                                const QString& layerIdText,
                                const qint64 currentFrame)
{
  if (layerIdText.trimmed().isEmpty()) {
    return false;
  }

  auto* svc = ArtifactProjectService::instance();
  if (!svc) {
    return false;
  }

  auto result = svc->findComposition(compositionId);
  if (!result.success) {
    return false;
  }

  ArtifactCompositionPtr comp = result.ptr.lock();
  if (!comp) {
    return false;
  }

  auto layer = comp->layerById(LayerID(layerIdText));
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
      collectRippleLaterLayers(comp, layer->id(), oldOutPoint);

  if (!applyTimelineLayerRangeEdit(compositionId, layerIdText, oldInPoint,
                                   newDuration, false)) {
    return false;
  }

  if (rippleDelta == 0 || rippleLayers.isEmpty()) {
    return true;
  }

  for (const auto& rippleLayer : rippleLayers) {
    if (!rippleLayer) {
      continue;
    }

    const qint64 followerOldIn = rippleLayer->inPoint().framePosition();
    const qint64 followerOldOut = rippleLayer->outPoint().framePosition();
    const qint64 followerOldStart = rippleLayer->startTime().framePosition();
    const qint64 followerNewIn = std::max<qint64>(0, followerOldIn + rippleDelta);
    const qint64 actualDelta = followerNewIn - followerOldIn;
    if (actualDelta == 0) {
      continue;
    }

    rippleLayer->setInPoint(FramePosition(followerNewIn));
    rippleLayer->setOutPoint(
        FramePosition(std::max<qint64>(followerNewIn + 1,
                                       followerOldOut + actualDelta)));
    // target 側の applyTimelineLayerRangeEdit と整合させるため、startTime も
    // in/out と同じ delta で移動させる。これを忘れると follower の内部タイミング
    // （source clip の再生開始位置）が in/out だけズレて破綻する。
    rippleLayer->setStartTime(
        FramePosition(std::max<qint64>(0, followerOldStart + actualDelta)));
    shiftAnimatableLayerKeyframes(comp, rippleLayer, actualDelta);
    rippleLayer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{compositionId.toString(), rippleLayer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
  }

  return true;
}

class MoveLayerToFrameCommand final : public UndoCommand {
public:
  MoveLayerToFrameCommand(CompositionID compositionId, LayerID layerId,
                          qint64 targetStart,
                          QVector<TimelineLayerStateSnapshot> beforeSnapshots)
      : compositionId_(std::move(compositionId)), layerId_(std::move(layerId)),
        targetStart_(targetStart), beforeSnapshots_(std::move(beforeSnapshots)) {}
  void undo() override {
    auto comp = safeCompositionLookup(compositionId_);
    lastOperationSucceeded_ = comp &&
        restoreTimelineLayerStateSnapshots(comp, beforeSnapshots_);
  }
  void redo() override {
    auto comp = safeCompositionLookup(compositionId_);
    if (!comp) { lastOperationSucceeded_ = false; return; }
    const auto layer = comp->layerById(layerId_);
    if (!layer) { lastOperationSucceeded_ = false; return; }
    lastOperationSucceeded_ = applyTimelineLayerMove(
        compositionId_, layerId_.toString(), targetStart_, 0.0);
  }
  QString label() const override { return QStringLiteral("Move Layer Edge"); }
  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }
private:
  CompositionID compositionId_;
  LayerID layerId_;
  qint64 targetStart_ = 0;
  QVector<TimelineLayerStateSnapshot> beforeSnapshots_;
  bool lastOperationSucceeded_ = true;
};

class TrimLayerToFrameCommand final : public UndoCommand {
public:
  TrimLayerToFrameCommand(CompositionID compositionId, LayerID layerId,
                          qint64 startFrame, qint64 durationFrame,
                          QVector<TimelineLayerStateSnapshot> beforeSnapshots)
      : compositionId_(std::move(compositionId)), layerId_(std::move(layerId)),
        startFrame_(startFrame), durationFrame_(durationFrame),
        beforeSnapshots_(std::move(beforeSnapshots)) {}
  void undo() override {
    auto comp = safeCompositionLookup(compositionId_);
    lastOperationSucceeded_ = comp &&
        restoreTimelineLayerStateSnapshots(comp, beforeSnapshots_);
  }
  void redo() override {
    lastOperationSucceeded_ = applyTimelineLayerTrim(
        compositionId_, layerId_.toString(), startFrame_, durationFrame_);
  }
  QString label() const override { return QStringLiteral("Trim Layer Edge"); }
  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }
private:
  CompositionID compositionId_;
  LayerID layerId_;
  qint64 startFrame_ = 0;
  qint64 durationFrame_ = 1;
  QVector<TimelineLayerStateSnapshot> beforeSnapshots_;
  bool lastOperationSucceeded_ = true;
};

class DeleteLayerAnimationCommand final : public UndoCommand {
public:
  DeleteLayerAnimationCommand(CompositionID compositionId, LayerID layerId,
                              QVector<TimelineLayerStateSnapshot> beforeSnapshots)
      : compositionId_(std::move(compositionId)), layerId_(std::move(layerId)),
        beforeSnapshots_(std::move(beforeSnapshots)) {}
  void undo() override {
    auto comp = safeCompositionLookup(compositionId_);
    lastOperationSucceeded_ = comp &&
        restoreTimelineLayerStateSnapshots(comp, beforeSnapshots_);
  }
  void redo() override {
    auto comp = safeCompositionLookup(compositionId_);
    const auto layer = comp ? comp->layerById(layerId_) : nullptr;
    if (!layer || layer->isTimingLocked()) { lastOperationSucceeded_ = false; return; }
    for (const auto& ref : collectAnimatablePropertyRefs({layer})) {
      if (const auto property = layer->getProperty(ref.propertyPath))
        property->clearKeyFrames();
    }
    layer->changed();
    lastOperationSucceeded_ = true;
  }
  QString label() const override { return QStringLiteral("Delete Animation"); }
  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }
private:
  CompositionID compositionId_;
  LayerID layerId_;
  QVector<TimelineLayerStateSnapshot> beforeSnapshots_;
  bool lastOperationSucceeded_ = true;
};

class RippleTrimOutCommand final : public UndoCommand {
public:
  RippleTrimOutCommand(CompositionID compositionId, LayerID layerId,
                       qint64 currentFrame,
                       QVector<TimelineLayerStateSnapshot> beforeSnapshots)
      : compositionId_(std::move(compositionId)),
        layerId_(std::move(layerId)), currentFrame_(currentFrame),
        beforeSnapshots_(std::move(beforeSnapshots)) {}

  void undo() override
  {
    lastOperationSucceeded_ = false;
    auto comp = safeCompositionLookup(compositionId_);
    if (!comp) {
      return;
    }

    lastOperationSucceeded_ =
        restoreTimelineLayerStateSnapshots(comp, beforeSnapshots_);
    if (!lastOperationSucceeded_) return;
    if (auto* mgr = UndoManager::instance()) {
      mgr->notifyAnythingChanged();
    }
  }

  void redo() override
  {
    lastOperationSucceeded_ =
        applyTimelineRippleTrimOut(compositionId_, layerId_.toString(),
                                   currentFrame_);
    if (lastOperationSucceeded_) {
      if (auto* mgr = UndoManager::instance()) {
        mgr->notifyAnythingChanged();
      }
    }
  }

  QString label() const override { return QStringLiteral("Ripple Trim Out"); }
  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

private:
  CompositionID compositionId_;
  LayerID layerId_;
  qint64 currentFrame_ = 0;
  QVector<TimelineLayerStateSnapshot> beforeSnapshots_;
  bool lastOperationSucceeded_ = true;
};

// Phase 2: Ripple Trim In
bool applyTimelineRippleTrimIn(const CompositionID& compositionId,
                               const QString& layerIdText,
                               const qint64 currentFrame)
{
  if (layerIdText.trimmed().isEmpty()) {
    return false;
  }

  auto* svc = ArtifactProjectService::instance();
  if (!svc) {
    return false;
  }

  auto result = svc->findComposition(compositionId);
  if (!result.success) {
    return false;
  }

  ArtifactCompositionPtr comp = result.ptr.lock();
  if (!comp) {
    return false;
  }

  auto layer = comp->layerById(LayerID(layerIdText));
  if (!layer) {
    return false;
  }

  const qint64 oldInPoint = layer->inPoint().framePosition();
  const qint64 oldOutPoint = layer->outPoint().framePosition();
  const qint64 newInPoint =
      std::max<qint64>(oldInPoint,
                       std::min<qint64>(oldOutPoint - 1, currentFrame));
  const qint64 rippleDelta = -(newInPoint - oldInPoint);

  const auto rippleLayers =
      collectRippleLaterLayers(comp, layer->id(), oldInPoint);

  // target 側: inPoint を詰め、startTime と keyframe を追従させる。outPoint は動かさない。
  const qint64 newOutPoint = oldOutPoint;
  const qint64 inPointDelta = newInPoint - oldInPoint;

  layer->setInPoint(FramePosition(newInPoint));
  layer->setOutPoint(FramePosition(newOutPoint));
  if (inPointDelta != 0) {
    const qint64 oldStartTime = layer->startTime().framePosition();
    layer->setStartTime(FramePosition(std::max<qint64>(0, oldStartTime + inPointDelta)));
    shiftAnimatableLayerKeyframes(comp, layer, inPointDelta);
    layer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{compositionId.toString(), layer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
  }

  if (rippleDelta == 0 || rippleLayers.isEmpty()) {
    return true;
  }

  for (const auto& rippleLayer : rippleLayers) {
    if (!rippleLayer) {
      continue;
    }

    const qint64 followerOldIn = rippleLayer->inPoint().framePosition();
    const qint64 followerOldOut = rippleLayer->outPoint().framePosition();
    const qint64 followerOldStart = rippleLayer->startTime().framePosition();
    const qint64 followerNewIn = std::max<qint64>(0, followerOldIn + rippleDelta);
    const qint64 actualDelta = followerNewIn - followerOldIn;
    if (actualDelta == 0) {
      continue;
    }

    rippleLayer->setInPoint(FramePosition(followerNewIn));
    rippleLayer->setOutPoint(
        FramePosition(std::max<qint64>(followerNewIn + 1,
                                       followerOldOut + actualDelta)));
    rippleLayer->setStartTime(
        FramePosition(std::max<qint64>(0, followerOldStart + actualDelta)));
    shiftAnimatableLayerKeyframes(comp, rippleLayer, actualDelta);
    rippleLayer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{compositionId.toString(), rippleLayer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
  }

  return true;
}

// Phase 2: Ripple Delete (Close Gap) - target を 0 幅に潰して後続を詰める。
bool applyTimelineRippleDelete(const CompositionID& compositionId,
                               const QString& layerIdText)
{
  if (layerIdText.trimmed().isEmpty()) {
    return false;
  }

  auto* svc = ArtifactProjectService::instance();
  if (!svc) {
    return false;
  }

  auto result = svc->findComposition(compositionId);
  if (!result.success) {
    return false;
  }

  ArtifactCompositionPtr comp = result.ptr.lock();
  if (!comp) {
    return false;
  }

  auto layer = comp->layerById(LayerID(layerIdText));
  if (!layer) {
    return false;
  }

  const qint64 oldInPoint = layer->inPoint().framePosition();
  const qint64 oldOutPoint = layer->outPoint().framePosition();
  const qint64 oldDuration = std::max<qint64>(1, oldOutPoint - oldInPoint);
  const qint64 rippleDelta = -oldDuration;

  const auto rippleLayers =
      collectRippleLaterLayers(comp, layer->id(), oldInPoint);

  layer->setInPoint(FramePosition(oldInPoint));
  layer->setOutPoint(FramePosition(oldInPoint + 1));
  layer->changed();
  ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
      LayerChangedEvent{compositionId.toString(), layer->id().toString(),
                        LayerChangedEvent::ChangeType::Modified});

  if (rippleDelta == 0 || rippleLayers.isEmpty()) {
    return true;
  }

  for (const auto& rippleLayer : rippleLayers) {
    if (!rippleLayer) {
      continue;
    }

    const qint64 followerOldIn = rippleLayer->inPoint().framePosition();
    const qint64 followerOldOut = rippleLayer->outPoint().framePosition();
    const qint64 followerOldStart = rippleLayer->startTime().framePosition();
    const qint64 followerNewIn = std::max<qint64>(0, followerOldIn + rippleDelta);
    const qint64 actualDelta = followerNewIn - followerOldIn;
    if (actualDelta == 0) {
      continue;
    }

    rippleLayer->setInPoint(FramePosition(followerNewIn));
    rippleLayer->setOutPoint(
        FramePosition(std::max<qint64>(followerNewIn + 1,
                                       followerOldOut + actualDelta)));
    rippleLayer->setStartTime(
        FramePosition(std::max<qint64>(0, followerOldStart + actualDelta)));
    shiftAnimatableLayerKeyframes(comp, rippleLayer, actualDelta);
    rippleLayer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{compositionId.toString(), rippleLayer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
  }

  return true;
}

class RippleTrimInCommand final : public UndoCommand {
public:
  RippleTrimInCommand(CompositionID compositionId, LayerID layerId,
                      qint64 currentFrame,
                      QVector<TimelineLayerStateSnapshot> beforeSnapshots)
      : compositionId_(std::move(compositionId)),
        layerId_(std::move(layerId)), currentFrame_(currentFrame),
        beforeSnapshots_(std::move(beforeSnapshots)) {}

  void undo() override
  {
    lastOperationSucceeded_ = false;
    auto comp = safeCompositionLookup(compositionId_);
    if (!comp) {
      return;
    }
    lastOperationSucceeded_ =
        restoreTimelineLayerStateSnapshots(comp, beforeSnapshots_);
    if (!lastOperationSucceeded_) return;
    if (auto* mgr = UndoManager::instance()) {
      mgr->notifyAnythingChanged();
    }
  }

  void redo() override
  {
    lastOperationSucceeded_ =
        applyTimelineRippleTrimIn(compositionId_, layerId_.toString(),
                                  currentFrame_);
    if (lastOperationSucceeded_) {
      if (auto* mgr = UndoManager::instance()) {
        mgr->notifyAnythingChanged();
      }
    }
  }

  QString label() const override { return QStringLiteral("Ripple Trim In"); }
  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

private:
  CompositionID compositionId_;
  LayerID layerId_;
  qint64 currentFrame_ = 0;
  QVector<TimelineLayerStateSnapshot> beforeSnapshots_;
  bool lastOperationSucceeded_ = true;
};

class RippleDeleteCommand final : public UndoCommand {
public:
  RippleDeleteCommand(CompositionID compositionId, LayerID layerId,
                      QVector<TimelineLayerStateSnapshot> beforeSnapshots)
      : compositionId_(std::move(compositionId)),
        layerId_(std::move(layerId)),
        beforeSnapshots_(std::move(beforeSnapshots)) {}

  void undo() override
  {
    lastOperationSucceeded_ = false;
    auto comp = safeCompositionLookup(compositionId_);
    if (!comp) {
      return;
    }
    lastOperationSucceeded_ =
        restoreTimelineLayerStateSnapshots(comp, beforeSnapshots_);
    if (!lastOperationSucceeded_) return;
    if (auto* mgr = UndoManager::instance()) {
      mgr->notifyAnythingChanged();
    }
  }

  void redo() override
  {
    lastOperationSucceeded_ =
        applyTimelineRippleDelete(compositionId_, layerId_.toString());
    if (lastOperationSucceeded_) {
      if (auto* mgr = UndoManager::instance()) {
        mgr->notifyAnythingChanged();
      }
    }
  }

  QString label() const override { return QStringLiteral("Ripple Delete"); }
  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

private:
  CompositionID compositionId_;
  LayerID layerId_;
  QVector<TimelineLayerStateSnapshot> beforeSnapshots_;
  bool lastOperationSucceeded_ = true;
};

bool applyTimelineLayerSlide(const CompositionID& compositionId,
                             const QString& layerIdText,
                             const qint64 newStartFrame)
{
  if (layerIdText.trimmed().isEmpty()) return false;
  auto* svc = ArtifactProjectService::instance();
  if (!svc) return false;
  auto result = svc->findComposition(compositionId);
  if (!result.success) return false;
  ArtifactCompositionPtr comp = result.ptr.lock();
  if (!comp) return false;
  auto layer = comp->layerById(LayerID(layerIdText));
  if (!layer || layer->isTimingLocked()) return false;

  const qint64 oldInPoint = layer->inPoint().framePosition();
  const qint64 oldOutPoint = layer->outPoint().framePosition();
  const qint64 oldDuration = std::max<qint64>(1, oldOutPoint - oldInPoint);
  const qint64 inPoint = std::max<qint64>(0, newStartFrame);
  const qint64 outPoint = std::max<qint64>(inPoint + 1, inPoint + oldDuration);

  layer->setInPoint(FramePosition(inPoint));
  layer->setOutPoint(FramePosition(outPoint));

  const qint64 inPointDelta = inPoint - oldInPoint;
  if (inPointDelta != 0) {
    for (const auto &group : layer->getLayerPropertyGroups()) {
      for (const auto &property : group.sortedProperties()) {
        if (!property || !property->isAnimatable()) continue;
        const auto keyframes = property->getKeyFrames();
        if (keyframes.empty()) continue;
        property->clearKeyFrames();
        const int64_t fps = timelineFrameRateScale(comp);
        for (const auto &keyframe : keyframes) {
          const RationalTime shiftedTime(
              std::max<int64_t>(0, keyframe.time.rescaledTo(fps) + inPointDelta), fps);
          property->addKeyFrame(
              shiftedTime, keyframe.value.isValid() ? keyframe.value : property->getValue(),
              keyframe.interpolation, keyframe.cp1_x, keyframe.cp1_y,
              keyframe.cp2_x, keyframe.cp2_y, keyframe.roving);
          property->setKeyFrameAnchorAt(shiftedTime, keyframe.anchor);
          property->setKeyFrameColorLabelAt(shiftedTime, keyframe.colorLabel);
          property->setKeyFrameSoftAt(shiftedTime, keyframe.soft);
        }
      }
    }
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

  void undo() override
  {
    lastOperationSucceeded_ = false;
    auto comp = safeCompositionLookup(compositionId_);
    if (!comp) return;
    lastOperationSucceeded_ =
        restoreTimelineLayerStateSnapshots(comp, beforeSnapshots_);
    if (!lastOperationSucceeded_) return;
    if (auto* mgr = UndoManager::instance()) {
      mgr->notifyAnythingChanged();
    }
  }

  void redo() override
  {
    lastOperationSucceeded_ =
        applyTimelineLayerSlide(compositionId_, layerId_.toString(),
                                newStartFrame_);
    if (lastOperationSucceeded_) {
      if (auto* mgr = UndoManager::instance()) {
        mgr->notifyAnythingChanged();
      }
    }
  }

  QString label() const override { return QStringLiteral("Slide Clip"); }
  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

private:
  CompositionID compositionId_;
  LayerID layerId_;
  qint64 newStartFrame_ = 0;
  QVector<TimelineLayerStateSnapshot> beforeSnapshots_;
  bool lastOperationSucceeded_ = true;
};

bool propertyValueAsCurveNumber(const ArtifactCore::AbstractProperty &property,
                               const QVariant &value, double &outValue)
{
  switch (property.getType()) {
  case ArtifactCore::PropertyType::Float:
  case ArtifactCore::PropertyType::Integer:
  case ArtifactCore::PropertyType::Boolean:
    outValue = value.toDouble();
    return true;
  default:
    return false;
  }
}

QString curveTrackLabel(const ArtifactAbstractLayerPtr &layer,
                        const ArtifactCore::AbstractProperty &property)
{
  const QString layerName = layer ? layer->layerName().trimmed() : QString();
  const QString propertyLabel = property.metadata().displayLabel.trimmed();
  const QString effectivePropertyLabel =
      propertyLabel.isEmpty() ? property.getName() : propertyLabel;
  if (layerName.isEmpty()) {
    return effectivePropertyLabel;
  }
  return QStringLiteral("%1 / %2").arg(layerName, effectivePropertyLabel);
}

QColor curveTrackColor(const ArtifactAbstractLayerPtr &layer,
                       const QString &propertyPath)
{
  QColor color = layerTimelineColor(layer);
  if (!color.isValid()) {
    color = QColor(159, 138, 255);
  }

  const int hueShift = static_cast<int>(qHash(propertyPath) % 31) - 15;
  int hue = color.hsvHue();
  if (hue < 0) {
    hue = 220;
  }
  hue = (hue + hueShift + 360) % 360;
  const int sat = std::clamp(color.hsvSaturation() + 16, 70, 255);
  const int val = std::clamp(color.value() + 8, 110, 255);
  color.setHsv(hue, sat, val, 255);
  return color;
}

struct CurveEditorSnapshot {
  std::vector<ArtifactCore::CurveTrack> tracks;
  QVector<CurveTrackBinding> bindings;
  QString signature;
  QString summary;
};

QString formatKeyframeCountSummary(int count);
QString formatCurveTrackCountSummary(int count);

int curveTrackIndexForSelection(
    const QVector<CurveTrackBinding>& bindings,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& markers)
{
  if (bindings.isEmpty() || markers.isEmpty()) {
    return -1;
  }

  for (const auto& marker : markers) {
    for (int i = 0; i < bindings.size(); ++i) {
      const auto& binding = bindings[i];
      if (binding.layerId == marker.layerId &&
          binding.propertyPath == marker.propertyPath) {
        return i;
      }
    }
  }
  return -1;
}

CurveEditorSnapshot buildCurveEditorSnapshot(
    const ArtifactCompositionPtr &composition,
    ArtifactLayerSelectionManager *selectionManager)
{
  CurveEditorSnapshot snapshot;
  const auto layers = selectedTimelineLayers(selectionManager);
  if (layers.isEmpty()) {
    snapshot.summary = QStringLiteral("Select a layer to continue");
    return snapshot;
  }

  const double fps = timelineFrameRateFallback(composition);

  QStringList signatureParts;
  int totalKeyCount = 0;
  for (const auto &layer : layers) {
    if (!layer) {
      continue;
    }

    const auto layerGroups = layer->getLayerPropertyGroups();
    for (const auto &group : layerGroups) {
      for (const auto &property : group.sortedProperties()) {
        if (!property || !property->isAnimatable()) {
          continue;
        }

        const auto keyframes = property->getKeyFrames();
        if (keyframes.empty()) {
          continue;
        }

        double firstValue = 0.0;
        if (!propertyValueAsCurveNumber(*property, keyframes.front().value, firstValue)) {
          continue;
        }

        ArtifactCore::CurveTrack track;
        track.name = curveTrackLabel(layer, *property);
        track.color = curveTrackColor(layer, property->getName());
        track.visible = true;
        track.keys.reserve(keyframes.size());

        QVector<double> framePositions;
        QVector<double> numericValues;
        framePositions.reserve(static_cast<int>(keyframes.size()));
        numericValues.reserve(static_cast<int>(keyframes.size()));

        bool supported = true;
        for (const auto &keyframe : keyframes) {
          double numericValue = 0.0;
          if (!propertyValueAsCurveNumber(*property, keyframe.value, numericValue)) {
            supported = false;
            break;
          }
          framePositions.push_back(static_cast<double>(
              keyframe.time.rescaledTo(static_cast<int64_t>(std::round(fps)))));
          numericValues.push_back(numericValue);
        }

        if (!supported || framePositions.isEmpty()) {
          continue;
        }

        for (int i = 0; i < static_cast<int>(framePositions.size()); ++i) {
          const double frame = framePositions[i];
          const double value = numericValues[i];

          const double prevFrame = (i > 0) ? framePositions[i - 1] : frame;
          const double nextFrame = (i + 1 < framePositions.size())
                                       ? framePositions[i + 1]
                                       : frame;
          const double prevValue = (i > 0) ? numericValues[i - 1] : value;
          const double nextValue = (i + 1 < numericValues.size())
                                       ? numericValues[i + 1]
                                       : value;

          ArtifactCore::CurveKey curveKey;
          curveKey.frame = static_cast<int64_t>(std::llround(frame));
          curveKey.value = static_cast<float>(value);
           if (keyframes[i].interpolation != ArtifactCore::InterpolationType::Constant) {
            const double inFrameSpan = std::max(1.0, (frame - prevFrame) / 3.0);
            const double outFrameSpan = std::max(1.0, (nextFrame - frame) / 3.0);
            const double inSlope = (frame > prevFrame) ? ((value - prevValue) / (frame - prevFrame)) : 0.0;
            const double outSlope = (nextFrame > frame) ? ((nextValue - value) / (nextFrame - frame)) : 0.0;

            curveKey.inHandleFrame = -static_cast<int64_t>(std::llround(inFrameSpan));
            curveKey.outHandleFrame = static_cast<int64_t>(std::llround(outFrameSpan));
            curveKey.inHandleValue = static_cast<float>(-inSlope * inFrameSpan);
            curveKey.outHandleValue = static_cast<float>(outSlope * outFrameSpan);
          }

          track.keys.push_back(curveKey);
          signatureParts.push_back(QStringLiteral("%1:%2:%3:%4")
                                       .arg(layer->id().toString(),
                                            property->getName(),
                                            QString::number(curveKey.frame),
                                            QString::number(curveKey.value, 'f', 6)));
        }

        totalKeyCount += static_cast<int>(track.keys.size());
        snapshot.bindings.push_back(CurveTrackBinding{layer->id(), property->getName()});
        snapshot.tracks.push_back(std::move(track));
      }
    }
  }

  snapshot.signature = signatureParts.join(QLatin1Char('|'));
  if (snapshot.tracks.empty()) {
    snapshot.summary = QStringLiteral("No editable numeric keyframes");
  } else {
    snapshot.summary = QStringLiteral("%1, %2")
                          .arg(formatCurveTrackCountSummary(static_cast<int>(snapshot.tracks.size())))
                          .arg(formatKeyframeCountSummary(totalKeyCount));
  }
  return snapshot;
}

QString curveEditorSummaryForTracks(
    const std::vector<ArtifactCore::CurveTrack> &tracks) {
  int totalKeyCount = 0;
  for (const auto &track : tracks) {
    totalKeyCount += static_cast<int>(track.keys.size());
  }
  if (tracks.empty()) {
    return QStringLiteral("No editable numeric keyframes");
  }
  return QStringLiteral("%1, %2")
      .arg(formatCurveTrackCountSummary(static_cast<int>(tracks.size())))
      .arg(formatKeyframeCountSummary(totalKeyCount));
}

ArtifactCore::AbstractPropertyPtr findLayerPropertyByPath(
    const ArtifactAbstractLayerPtr& layer, const QString& propertyPath);

QVector<qint64> collectSelectedKeyframeFrames(
    const ArtifactCompositionPtr& composition,
    ArtifactLayerSelectionManager* selectionManager)
{
  QVector<qint64> frames;
  if (!composition || !selectionManager) {
    return frames;
  }

  const auto layers = selectedTimelineLayers(selectionManager);
  if (layers.isEmpty()) {
    return frames;
  }

  const double fps = timelineFrameRateFallback(composition);
  QSet<qint64> seenFrames;
  for (const auto& layer : layers) {
    if (!layer) {
      continue;
    }
    const auto groups = layer->getLayerPropertyGroups();
    for (const auto& group : groups) {
      for (const auto& property : group.sortedProperties()) {
        if (!property || !property->isAnimatable()) {
          continue;
        }
        const auto keyframes = property->getKeyFrames();
        for (const auto& keyframe : keyframes) {
          const qint64 frame =
              keyframe.time.rescaledTo(static_cast<int64_t>(std::round(fps)));
          if (seenFrames.contains(frame)) {
            continue;
          }
          seenFrames.insert(frame);
          frames.push_back(frame);
        }
      }
    }
  }

  std::sort(frames.begin(), frames.end());
  return frames;
}

QJsonArray serializeSelectedKeyframes(
    const ArtifactCompositionPtr& composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& markers)
{
  QJsonArray keyframes;
  if (!composition || markers.isEmpty()) {
    return keyframes;
  }

  const double fps = timelineFrameRateFallback(composition);
  QSet<QString> seen;
  for (const auto& marker : markers) {
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    const QString dedupeKey =
        QStringLiteral("%1|%2|%3").arg(marker.layerId.toString(), marker.propertyPath,
                                        QString::number(frame));
    if (seen.contains(dedupeKey)) {
      continue;
    }
    seen.insert(dedupeKey);

    auto layer = composition->layerById(marker.layerId);
    if (!layer) {
      continue;
    }
    const auto property = findLayerPropertyByPath(layer, marker.propertyPath);
    if (!property) {
      continue;
    }

    const RationalTime time(frame, static_cast<int64_t>(std::llround(fps)));
    const auto keyframesAtProperty = property->getKeyFrames();
    const auto it = std::find_if(keyframesAtProperty.cbegin(), keyframesAtProperty.cend(),
                                 [&time](const ArtifactCore::KeyFrame& keyframe) {
                                   return keyframe.time == time;
                                 });
    if (it == keyframesAtProperty.cend()) {
      continue;
    }

    QJsonObject record;
    record.insert(QStringLiteral("layerId"), marker.layerId.toString());
    record.insert(QStringLiteral("propertyPath"), marker.propertyPath);
    record.insert(QStringLiteral("frame"), static_cast<qint64>(frame));
    record.insert(QStringLiteral("value"), QJsonValue::fromVariant(it->value));
    record.insert(QStringLiteral("interpolation"), static_cast<int>(it->interpolation));
    record.insert(QStringLiteral("cp1_x"), it->cp1_x);
    record.insert(QStringLiteral("cp1_y"), it->cp1_y);
    record.insert(QStringLiteral("cp2_x"), it->cp2_x);
    record.insert(QStringLiteral("cp2_y"), it->cp2_y);
    keyframes.append(record);
  }

  return keyframes;
}

QJsonArray serializeSelectedKeyframeEasing(
    const ArtifactCompositionPtr& composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& markers)
{
  QJsonArray easing;
  if (!composition || markers.isEmpty()) {
    return easing;
  }

  const double fps = timelineFrameRateFallback(composition);
  QSet<QString> seen;
  for (const auto& marker : markers) {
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

    const RationalTime time(frame, static_cast<int64_t>(std::llround(fps)));
    const auto keyframesAtProperty = property->getKeyFrames();
    const auto it = std::find_if(keyframesAtProperty.cbegin(), keyframesAtProperty.cend(),
                                 [&time](const ArtifactCore::KeyFrame& keyframe) {
                                   return keyframe.time == time;
                                 });
    if (it == keyframesAtProperty.cend()) {
      continue;
    }

    QJsonObject record;
    record.insert(QStringLiteral("layerId"), marker.layerId.toString());
    record.insert(QStringLiteral("propertyPath"), marker.propertyPath);
    record.insert(QStringLiteral("frame"), static_cast<qint64>(frame));
    record.insert(QStringLiteral("interpolation"), static_cast<int>(it->interpolation));
    record.insert(QStringLiteral("cp1_x"), it->cp1_x);
    record.insert(QStringLiteral("cp1_y"), it->cp1_y);
    record.insert(QStringLiteral("cp2_x"), it->cp2_x);
    record.insert(QStringLiteral("cp2_y"), it->cp2_y);
    easing.append(record);
  }

  return easing;
}

QVector<InterpolationChangeRecord> buildKeyframeEasingChangeRecords(
    const ArtifactCompositionPtr& composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& markers,
    const QJsonArray& easingRecords)
{
  QVector<InterpolationChangeRecord> records;
  if (!composition || markers.isEmpty() || easingRecords.isEmpty()) {
    return records;
  }

  const double fps = timelineFrameRateFallback(composition);
  QSet<QString> seen;
  QVector<QJsonObject> sources;
  sources.reserve(easingRecords.size());
  for (const auto& value : easingRecords) {
    if (!value.isObject()) {
      continue;
    }
    const QJsonObject obj = value.toObject();
    if (obj.value(QStringLiteral("propertyPath")).toString().trimmed().isEmpty()) {
      continue;
    }
    sources.push_back(obj);
  }
  if (sources.isEmpty()) {
    return records;
  }

  for (int markerIndex = 0; markerIndex < markers.size(); ++markerIndex) {
    const auto& marker = markers[markerIndex];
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

    const RationalTime time(frame, static_cast<int64_t>(std::llround(fps)));
    const auto keyframes = property->getKeyFrames();
    const auto it = std::find_if(keyframes.cbegin(), keyframes.cend(),
                                 [&time](const ArtifactCore::KeyFrame& keyframe) {
                                   return keyframe.time == time;
                                 });
    if (it == keyframes.cend()) {
      continue;
    }

    const QJsonObject source = sources[qMin(markerIndex, sources.size() - 1)];
    const auto interpolationType =
        static_cast<ArtifactCore::InterpolationType>(
            source.value(QStringLiteral("interpolation"))
                .toInt(static_cast<int>(ArtifactCore::InterpolationType::Linear)));
    ArtifactCore::KeyFrame after = *it;
    after.interpolation = interpolationType;
    after.cp1_x = static_cast<float>(source.value(QStringLiteral("cp1_x")).toDouble(after.cp1_x));
    after.cp1_y = static_cast<float>(source.value(QStringLiteral("cp1_y")).toDouble(after.cp1_y));
    after.cp2_x = static_cast<float>(source.value(QStringLiteral("cp2_x")).toDouble(after.cp2_x));
    after.cp2_y = static_cast<float>(source.value(QStringLiteral("cp2_y")).toDouble(after.cp2_y));

    records.push_back(InterpolationChangeRecord{
        layer,
        marker.propertyPath,
        time,
        *it,
        after,
    });
  }

  return records;
}

bool pasteKeyframesToLayers(
    const ArtifactCompositionPtr& composition,
    const QVector<ArtifactAbstractLayerPtr>& targetLayers,
    const QJsonArray& records,
    const qint64 targetFrame,
    QSet<QString>* outSelectionKeys = nullptr,
    int* outMergedExistingKeyframeCount = nullptr)
{
  if (!composition || targetLayers.isEmpty() || records.isEmpty()) {
    return false;
  }

  QVector<QJsonObject> sourceRecords;
  sourceRecords.reserve(records.size());
  qint64 minFrame = std::numeric_limits<qint64>::max();
  for (const auto& value : records) {
    if (!value.isObject()) {
      continue;
    }
    const QJsonObject record = value.toObject();
    const qint64 frame = record.value(QStringLiteral("frame")).toVariant().toLongLong();
    if (record.value(QStringLiteral("propertyPath")).toString().trimmed().isEmpty()) {
      continue;
    }
    minFrame = std::min(minFrame, frame);
    sourceRecords.push_back(record);
  }

  if (sourceRecords.isEmpty() || minFrame == std::numeric_limits<qint64>::max()) {
    return false;
  }

  const double fps = timelineFrameRateFallback(composition);
  if (outSelectionKeys) {
    outSelectionKeys->clear();
  }
  int mergedExistingKeyframeCount = 0;
  if (outMergedExistingKeyframeCount) {
    *outMergedExistingKeyframeCount = 0;
  }
  bool changed = false;
  for (const auto& layer : targetLayers) {
    if (!layer) {
      continue;
    }
    bool layerChanged = false;
    for (const auto& record : sourceRecords) {
      const QString propertyPath = record.value(QStringLiteral("propertyPath")).toString();
      const auto property = findLayerPropertyByPath(layer, propertyPath);
      if (!property || !property->isAnimatable()) {
        continue;
      }
      if (!timelinePropertyAllowedByKeyingSet(propertyPath)) {
        continue;
      }

      const qint64 sourceFrame =
          record.value(QStringLiteral("frame")).toVariant().toLongLong();
      const qint64 offset = sourceFrame - minFrame;
      const qint64 newFrame = std::max<qint64>(0, targetFrame + offset);
      const RationalTime time(newFrame, static_cast<int64_t>(std::llround(fps)));
      const QVariant value = record.value(QStringLiteral("value")).toVariant();
      const auto interpolationValue =
          static_cast<ArtifactCore::InterpolationType>(
              record.value(QStringLiteral("interpolation"))
                  .toInt(static_cast<int>(ArtifactCore::InterpolationType::Linear)));
      const float cp1_x =
          static_cast<float>(record.value(QStringLiteral("cp1_x")).toDouble(0.42));
      const float cp1_y =
          static_cast<float>(record.value(QStringLiteral("cp1_y")).toDouble(0.0));
      const float cp2_x =
          static_cast<float>(record.value(QStringLiteral("cp2_x")).toDouble(0.58));
      const float cp2_y =
          static_cast<float>(record.value(QStringLiteral("cp2_y")).toDouble(1.0));
      const bool roving = record.value(QStringLiteral("roving")).toBool(false);
      const auto anchorValue =
          static_cast<ArtifactCore::KeyFrame::Anchor>(
              record.value(QStringLiteral("anchor"))
                  .toInt(static_cast<int>(ArtifactCore::KeyFrame::Anchor::Absolute)));
      const auto colorLabelValue =
          static_cast<ArtifactCore::KeyFrame::ColorLabel>(
              record.value(QStringLiteral("colorLabel"))
                  .toInt(static_cast<int>(ArtifactCore::KeyFrame::ColorLabel::None)));

      if (property->hasKeyFrameAt(time)) {
        ++mergedExistingKeyframeCount;
      }
      property->addKeyFrame(time,
                            value.isValid() ? value : property->getValue(),
                            interpolationValue, cp1_x, cp1_y, cp2_x, cp2_y,
                            roving);
      property->setKeyFrameAnchorAt(time, anchorValue);
      property->setKeyFrameColorLabelAt(time, colorLabelValue);
      property->setKeyFrameSoftAt(time, record.value(QStringLiteral("soft")).toBool(false));
      if (outSelectionKeys) {
        outSelectionKeys->insert(keyframeSelectionKey(
            layer->id(), propertyPath, newFrame));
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

bool applyKeyframeEditAtFrame(const ArtifactCompositionPtr& composition,
                              const ArtifactAbstractLayerPtr& layer,
                              const qint64 frame,
                              const bool removeKeyframes)
{
  if (!composition || !layer) {
    return false;
  }

  const double fps = timelineFrameRateFallback(composition);
  const RationalTime nowTime(frame, static_cast<int64_t>(std::llround(fps)));

  bool changed = false;
  for (const auto& group : layer->getLayerPropertyGroups()) {
    for (const auto& property : group.sortedProperties()) {
      if (!property || !property->isAnimatable()) {
        continue;
      }
      if (removeKeyframes) {
        if (property->hasKeyFrameAt(nowTime)) {
          property->removeKeyFrame(nowTime);
          changed = true;
        }
      } else if (!timelinePropertyAllowedByKeyingSet(property->getName())) {
        continue;
      } else {
        const QVariant value = property->interpolateValue(nowTime);
        property->addKeyFrame(nowTime, value.isValid() ? value : property->getValue());
        changed = true;
      }
    }
  }

  if (changed) {
    layer->setDirty(LayerDirtyFlag::Property);
    layer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{composition->id().toString(), layer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
  }
  return changed;
}

bool applyKeyframeEditAtFrame(const ArtifactCompositionPtr& composition,
                              const ArtifactAbstractLayerPtr& layer,
                              const QString& propertyPath,
                              const qint64 frame,
                              const bool removeKeyframes)
{
  if (!composition || !layer || propertyPath.trimmed().isEmpty()) {
    return false;
  }

  const double fps = timelineFrameRateFallback(composition);
  const RationalTime nowTime(frame, static_cast<int64_t>(std::llround(fps)));
  const auto property = findLayerPropertyByPath(layer, propertyPath);
  if (!property || !property->isAnimatable()) {
    return false;
  }

  bool changed = false;
  if (removeKeyframes) {
    if (property->hasKeyFrameAt(nowTime)) {
      property->removeKeyFrame(nowTime);
      changed = true;
    }
  } else if (!timelinePropertyAllowedByKeyingSet(propertyPath)) {
    return false;
  } else {
    const QVariant value = property->interpolateValue(nowTime);
    property->addKeyFrame(nowTime, value.isValid() ? value : property->getValue());
    changed = true;
  }

  if (changed) {
    layer->setDirty(LayerDirtyFlag::Property);
    layer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{composition->id().toString(), layer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
  }
  return changed;
}

QString interpolationTypeLabel(const ArtifactCore::InterpolationType type)
{
  switch (type) {
  case ArtifactCore::InterpolationType::Constant:
    return QStringLiteral("hold");
  case ArtifactCore::InterpolationType::Linear:
    return QStringLiteral("linear");
  case ArtifactCore::InterpolationType::EaseIn:
    return QStringLiteral("ease-in");
  case ArtifactCore::InterpolationType::EaseOut:
    return QStringLiteral("ease-out");
  case ArtifactCore::InterpolationType::EaseInOut:
    return QStringLiteral("ease-in-out");
  case ArtifactCore::InterpolationType::Bezier:
    return QStringLiteral("bezier");
  default:
    return QStringLiteral("interpolation");
  }
}

ArtifactCore::AbstractPropertyPtr findLayerPropertyByPath(
    const ArtifactAbstractLayerPtr& layer,
    const QString& propertyPath);

bool timelinePropertyAllowedByKeyingSet(const QString& propertyName)
{
  const auto* settings = ArtifactCore::ArtifactAppSettings::instance();
  if (!settings) {
    return true;
  }

  const QString mode = settings->timelineKeyingSetModeText();
  if (mode.compare(QStringLiteral("Transform Only"), Qt::CaseInsensitive) == 0) {
    return propertyName.startsWith(QStringLiteral("transform."), Qt::CaseInsensitive) ||
           propertyName.compare(QStringLiteral("layer.opacity"), Qt::CaseInsensitive) == 0;
  }

  if (mode.compare(QStringLiteral("Custom"), Qt::CaseInsensitive) == 0) {
    const QStringList customPaths = settings->timelineCustomKeyingSetPropertyPaths();
    if (customPaths.isEmpty()) {
      return propertyName.startsWith(QStringLiteral("transform."), Qt::CaseInsensitive) ||
             propertyName.compare(QStringLiteral("layer.opacity"), Qt::CaseInsensitive) == 0;
    }
    for (const auto& path : customPaths) {
      if (propertyName.compare(path.trimmed(), Qt::CaseInsensitive) == 0) {
        return true;
      }
    }
    return false;
  }

  return true;
}

bool applyInterpolationChangeRecords(
    const QVector<InterpolationChangeRecord>& records,
    const bool useAfter,
    const bool notifyUndoManager)
{
  if (records.isEmpty()) return false;
  for (const auto& record : records) {
    const auto layer = record.layer.lock();
    if (!layer || !findLayerPropertyByPath(layer, record.propertyPath)) {
      return false;
    }
  }
  QSet<QString> changedLayerIds;
  for (const auto& record : records) {
    auto layer = record.layer.lock();
    const auto property = findLayerPropertyByPath(layer, record.propertyPath);
    const auto& keyframe = useAfter ? record.after : record.before;
    property->addKeyFrame(keyframe.time,
                          keyframe.value.isValid() ? keyframe.value : property->getValue(),
                          keyframe.interpolation,
                          keyframe.cp1_x,
                          keyframe.cp1_y,
                          keyframe.cp2_x,
                          keyframe.cp2_y,
                          keyframe.roving);
    property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
    property->setKeyFrameColorLabelAt(keyframe.time, keyframe.colorLabel);
    property->setKeyFrameSoftAt(keyframe.time, keyframe.soft);
    layer->setDirty(LayerDirtyFlag::Property);
    layer->changed();
    changedLayerIds.insert(layer->id().toString());
  }

  for (const auto& record : records) {
    auto layer = record.layer.lock();
    if (!layer) {
      continue;
    }
    const QString layerKey = layer->id().toString();
    if (!changedLayerIds.contains(layerKey)) {
      continue;
    }
    if (auto* comp = static_cast<ArtifactAbstractComposition*>(layer->composition())) {
      ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
          LayerChangedEvent{comp->id().toString(), layer->id().toString(),
                            LayerChangedEvent::ChangeType::Modified});
    }
  }

  if (notifyUndoManager) {
    if (auto* mgr = UndoManager::instance()) {
      mgr->notifyAnythingChanged();
    }
  }
  return !changedLayerIds.isEmpty();
}

class ApplyInterpolationCommand final : public UndoCommand {
public:
  explicit ApplyInterpolationCommand(QVector<InterpolationChangeRecord> records,
                                     QString label = QStringLiteral("Apply Interpolation"))
      : records_(std::move(records)), label_(std::move(label)) {}

  void undo() override { lastOperationSucceeded_ = apply(false); }
  void redo() override { lastOperationSucceeded_ = apply(true); }
  QString label() const override { return label_; }
  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

private:
  QString label_;
  bool apply(const bool useAfter)
  {
    return applyInterpolationChangeRecords(records_, useAfter, true);
  }

  QVector<InterpolationChangeRecord> records_;
  bool lastOperationSucceeded_ = true;
};

namespace {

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
    const double v1 = curVal - prevVal;
    const double v2 = nextVal - curVal;

    const double valueSpan = nextVal - prevVal;
    const double vEps = 1e-6;
    if (std::fabs(valueSpan) <= vEps) {
        return false;
    }

    // Keep control-point coordinates in the normalized segment space. The
    // neighboring value deltas provide the local velocity estimate.
    float inX = 1.0f / 3.0f;
    float inY = static_cast<float>(v1 / (3.0 * valueSpan));
    float outX = 2.0f / 3.0f;
    float outY = static_cast<float>(1.0 - v2 / (3.0 * valueSpan));
    inY = std::clamp(inY, -2.0f, 2.0f);
    outY = std::clamp(outY, -2.0f, 2.0f);

    if (easeIn) {
        inY *= 0.0f;
        inX = std::min(inX, 0.33f);
    }
    if (easeOut) {
        outY *= 0.0f;
        outX = std::max(outX, 0.67f);
    }

    outCp1x = inX;
    outCp1y = inY;
    outCp2x = outX;
    outCp2y = outY;
    return true;
}

} // namespace

int applyInterpolationToSelectedKeyframesImpl(
    const ArtifactCompositionPtr& composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& markers,
    const ArtifactCore::InterpolationType interpolationType)
{
  if (!composition || markers.isEmpty()) {
    return 0;
  }

  const double fps = timelineFrameRateFallback(composition);
  QSet<QString> seen;
  QVector<InterpolationChangeRecord> records;

  for (const auto& marker : markers) {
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

    const RationalTime time(frame, static_cast<int64_t>(std::llround(fps)));
    const auto keyframes = property->getKeyFrames();
    const auto it = std::find_if(keyframes.cbegin(), keyframes.cend(),
                                 [&time](const ArtifactCore::KeyFrame& keyframe) {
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
  if (auto* mgr = UndoManager::instance()) {
    return mgr->push(std::make_unique<ApplyInterpolationCommand>(std::move(records)))
               ? appliedCount
               : 0;
  }
  return applyInterpolationChangeRecords(records, true, false)
             ? appliedCount
             : 0;
}

bool moveTimelineKeyframe(const ArtifactCompositionPtr& composition,
                          const ArtifactAbstractLayerPtr& layer,
                          const QString& propertyPath,
                          const qint64 fromFrame,
                          const qint64 toFrame,
                          bool* outMergedExistingKeyframe = nullptr)
{
  if (!composition || !layer || propertyPath.trimmed().isEmpty()) {
    return false;
  }
  if (fromFrame == toFrame) {
    return false;
  }

  const double fps = timelineFrameRateFallback(composition);
  const auto frameRange = composition->frameRange();
  const qint64 minFrame = frameRange.start();
  const qint64 maxFrame = std::max(minFrame, frameRange.end());
  const qint64 clampedFromFrame = std::clamp(fromFrame, minFrame, maxFrame);
  const qint64 clampedToFrame = std::clamp(toFrame, minFrame, maxFrame);
  const RationalTime fromTime(clampedFromFrame, static_cast<int64_t>(std::llround(fps)));
  const RationalTime toTime(clampedToFrame, static_cast<int64_t>(std::llround(fps)));

  ArtifactTimelineKeyframeModel model;
  if (outMergedExistingKeyframe) {
    auto prop = layer->getProperty(propertyPath);
    *outMergedExistingKeyframe = prop && prop->hasKeyFrameAt(toTime);
  }
  return model.moveKeyframe(composition->id(), layer->id(), propertyPath,
                            fromTime, toTime);
}

bool applyKeyframeEditAtPlayhead(const ArtifactCompositionPtr& composition,
                                 const LayerID& layerId,
                                 const bool removeKeyframes)
{
  if (!composition || layerId.isNil()) {
    return false;
  }

  auto layer = composition->layerById(layerId);
  if (!layer) {
    return false;
  }

  const double fps = timelineFrameRateFallback(composition);
  const RationalTime nowTime(static_cast<int64_t>(std::llround(
                                std::max<int64_t>(0, composition->framePosition().framePosition()))),
                             static_cast<int64_t>(std::llround(fps)));

  bool changed = false;
  for (const auto& group : layer->getLayerPropertyGroups()) {
    for (const auto& property : group.sortedProperties()) {
      if (!property || !property->isAnimatable()) {
        continue;
      }
      if (removeKeyframes) {
        if (property->hasKeyFrameAt(nowTime)) {
          property->removeKeyFrame(nowTime);
          changed = true;
        }
      } else if (!timelinePropertyAllowedByKeyingSet(property->getName())) {
        continue;
      } else {
        const QVariant value = property->interpolateValue(nowTime);
        property->addKeyFrame(nowTime, value.isValid() ? value : property->getValue());
        changed = true;
      }
    }
  }

  if (changed) {
    layer->setDirty(LayerDirtyFlag::Property);
    layer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{composition->id().toString(), layer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
  }
  return changed;
}

struct KeyframeNavigationState {
  int totalFrames = 0;
  int selectedLayerCount = 0;
  qint64 currentFrame = -1;
  bool currentFrameHasKeyframe = false;
  qint64 previousKeyframe = -1;
  qint64 nextKeyframe = -1;
  qint64 nearestKeyframe = -1;
  qint64 nearestKeyframeDelta = 0;
};

struct CurveEditorBinding {
  LayerID layerId;
  QString propertyPath;
};

struct CurveEditorPayload {
  std::vector<CurveTrack> tracks;
  QVector<CurveTrackBinding> bindings;
  QString signature;
  QString summary;
};

enum class CurveEditorGraphMode {
  Value,
  Speed,
};

ArtifactCore::AbstractPropertyPtr findLayerPropertyByPath(
    const ArtifactAbstractLayerPtr& layer, const QString& propertyPath)
{
  if (!layer || propertyPath.trimmed().isEmpty()) {
    return {};
  }

  const auto groups = layer->getLayerPropertyGroups();
  for (const auto& group : groups) {
    for (const auto& property : group.sortedProperties()) {
      if (!property) {
        continue;
      }
      if (property->getName() == propertyPath) {
        return property;
      }
    }
  }
  return {};
}

ArtifactCore::InterpolationType selectedKeyframeInterpolationType(
    const ArtifactCompositionPtr& composition,
    const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>& markers)
{
  if (!composition || markers.isEmpty()) {
    return ArtifactCore::InterpolationType::EaseInOut;
  }

  const double fps = timelineFrameRateFallback(composition);
  QHash<int, int> interpolationCounts;
  for (const auto& marker : markers) {
    const auto layer = composition->layerById(marker.layerId);
    if (!layer) {
      continue;
    }
    const auto property = findLayerPropertyByPath(layer, marker.propertyPath);
    if (!property) {
      continue;
    }

    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    const RationalTime time(frame, static_cast<int64_t>(std::llround(fps)));
    const auto keyframes = property->getKeyFrames();
    const auto it = std::find_if(keyframes.cbegin(), keyframes.cend(),
                                 [&time](const ArtifactCore::KeyFrame& keyframe) {
                                   return keyframe.time == time;
                                 });
    if (it != keyframes.cend()) {
      interpolationCounts[static_cast<int>(it->interpolation)] += 1;
    }
  }

  if (!interpolationCounts.isEmpty()) {
    int bestInterpolation = static_cast<int>(ArtifactCore::InterpolationType::EaseInOut);
    int bestCount = -1;
    for (auto it = interpolationCounts.cbegin(); it != interpolationCounts.cend(); ++it) {
      if (it.value() > bestCount) {
        bestCount = it.value();
        bestInterpolation = it.key();
      }
    }
    return static_cast<ArtifactCore::InterpolationType>(bestInterpolation);
  }

  return ArtifactCore::InterpolationType::EaseInOut;
}

QColor curveTrackColorForKey(const QString& key)
{
  const uint hash = qHash(key);
  return QColor::fromHsv(static_cast<int>(hash % 360), 170, 220, 255);
}

QString inputSurfaceModeLabel(const ArtifactCore::InputSurfaceState& state) {
  switch (state.mode) {
  case ArtifactCore::InputSurfaceMode::RealTimeCapture:
    return QStringLiteral("Real-time");
  case ArtifactCore::InputSurfaceMode::StepEntry:
    return QStringLiteral("Step");
  case ArtifactCore::InputSurfaceMode::Hybrid:
    return QStringLiteral("Hybrid");
  case ArtifactCore::InputSurfaceMode::Off:
  default:
    return QStringLiteral("Off");
  }
}

bool timelinePropertyMatchesChannel(
    const QString& propertyPath,
    const ArtifactTimelineTrackPainterView::PropertyChannelFilter filter)
{
  if (filter == ArtifactTimelineTrackPainterView::PropertyChannelFilter::All) return true;
  const QString path = propertyPath.toLower();
  const bool transform = path.startsWith(QStringLiteral("transform."));
  const bool audio = path.startsWith(QStringLiteral("audio.")) || path.contains(QStringLiteral("volume")) || path.contains(QStringLiteral("pan"));
  const bool effect = path.startsWith(QStringLiteral("effect.")) || path.startsWith(QStringLiteral("effects."));
  if (filter == ArtifactTimelineTrackPainterView::PropertyChannelFilter::Transform) return transform;
  if (filter == ArtifactTimelineTrackPainterView::PropertyChannelFilter::Audio) return audio;
  return filter == ArtifactTimelineTrackPainterView::PropertyChannelFilter::Effect ? effect : true;
}

CurveEditorPayload collectCurveEditorPayload(
    const ArtifactCompositionPtr& composition,
    ArtifactLayerSelectionManager* selectionManager,
    const ArtifactTimelineTrackPainterView::PropertyChannelFilter filter,
    const QSet<QString>& selectedPropertyPaths = {})
{
  CurveEditorPayload payload;
  if (!composition || !selectionManager) {
    return payload;
  }

  const double fps = timelineFrameRateFallback(composition);

  const auto layers = selectedTimelineLayers(selectionManager);
  if (layers.isEmpty()) {
    payload.summary = QStringLiteral("Select a layer to continue");
    return payload;
  }

  QStringList signatureParts;
  int totalKeyCount = 0;

  for (const auto& layer : layers) {
    if (!layer) {
      continue;
    }

    const auto groups = layer->getLayerPropertyGroups();
    for (const auto& group : groups) {
      for (const auto& property : group.sortedProperties()) {
        if (!property || !property->isAnimatable()) {
          continue;
        }
        if (!timelinePropertyMatchesChannel(property->getName(), filter)) continue;
        if (!selectedPropertyPaths.isEmpty() &&
            !selectedPropertyPaths.contains(property->getName())) continue;

        const auto keyframes = property->getKeyFrames();
        if (keyframes.empty()) {
          continue;
        }

        CurveTrack track;
        track.name = QStringLiteral("%1 / %2")
                         .arg(layer->layerName())
                         .arg(property->metadata().displayLabel.isEmpty()
                                  ? property->getName()
                                  : property->metadata().displayLabel);
        track.color = curveTrackColorForKey(layer->id().toString() + QLatin1Char('/') +
                                            property->getName());
        track.visible = true;

        QVector<qint64> frames;
        QVector<double> values;
        QVector<ArtifactCore::InterpolationType> interpolations;
        frames.reserve(static_cast<int>(keyframes.size()));
        values.reserve(static_cast<int>(keyframes.size()));
        interpolations.reserve(static_cast<int>(keyframes.size()));

        bool anyNumeric = false;
        for (const auto& keyframe : keyframes) {
          const qint64 frame = keyframe.time.rescaledTo(static_cast<int64_t>(std::round(fps)));
          const QVariant value = keyframe.value;
          if (!value.canConvert<double>()) {
            continue;
          }

          frames.push_back(frame);
          values.push_back(value.toDouble());
          interpolations.push_back(keyframe.interpolation);
          anyNumeric = true;
        }

        if (!anyNumeric || frames.isEmpty()) {
          continue;
        }

        for (int i = 0; i < frames.size(); ++i) {
          CurveKey curveKey;
          curveKey.frame = frames[i];
          curveKey.value = static_cast<float>(values[i]);
          curveKey.smooth = interpolations[i] == ArtifactCore::InterpolationType::Bezier;
          curveKey.constant = interpolations[i] == ArtifactCore::InterpolationType::Constant;
          const auto& sourceKeyframe = keyframes[static_cast<size_t>(i)];

          if (i > 0 && keyframes[static_cast<size_t>(i - 1)].interpolation ==
                           ArtifactCore::InterpolationType::Bezier) {
            const auto& prevKeyframe = keyframes[static_cast<size_t>(i - 1)];
            const double dt = std::max(
                1.0, static_cast<double>(frames[i] - frames[i - 1]));
            const double dv = values[i] - values[i - 1];
            curveKey.inHandleFrame = static_cast<int64_t>(
                std::llround((prevKeyframe.cp2_x - 1.0f) * dt));
            curveKey.inHandleValue = static_cast<float>(
                std::abs(dv) > 1e-6 ? (prevKeyframe.cp2_y - 1.0f) * dv : 0.0);
          }

          if (i + 1 < frames.size() &&
              sourceKeyframe.interpolation == ArtifactCore::InterpolationType::Bezier) {
            const double dt = std::max(
                1.0, static_cast<double>(frames[i + 1] - frames[i]));
            const double dv = values[i + 1] - values[i];
            curveKey.outHandleFrame = static_cast<int64_t>(
                std::llround(sourceKeyframe.cp1_x * dt));
            curveKey.outHandleValue = static_cast<float>(
                std::abs(dv) > 1e-6 ? sourceKeyframe.cp1_y * dv : 0.0);
          } else if (interpolations[i] != ArtifactCore::InterpolationType::Constant) {
            const double prevFrame = (i > 0) ? static_cast<double>(frames[i - 1])
                                             : static_cast<double>(frames[i]);
            const double nextFrame =
                (i + 1 < frames.size()) ? static_cast<double>(frames[i + 1])
                                        : static_cast<double>(frames[i]);
            const double prevValue = (i > 0) ? values[i - 1] : values[i];
            const double nextValue =
                (i + 1 < values.size()) ? values[i + 1] : values[i];
            const double inSpan =
                std::max(1.0, (static_cast<double>(frames[i]) - prevFrame) / 3.0);
            const double outSpan =
                std::max(1.0, (nextFrame - static_cast<double>(frames[i])) / 3.0);
            const double inSlope =
                (static_cast<double>(frames[i]) > prevFrame)
                    ? ((values[i] - prevValue) /
                       (static_cast<double>(frames[i]) - prevFrame))
                    : 0.0;
            const double outSlope =
                (nextFrame > static_cast<double>(frames[i]))
                    ? ((nextValue - values[i]) /
                       (nextFrame - static_cast<double>(frames[i])))
                    : 0.0;

            if (i > 0) {
              curveKey.inHandleFrame = -static_cast<int64_t>(std::llround(inSpan));
              curveKey.inHandleValue = static_cast<float>(-inSlope * inSpan);
            }
            if (i + 1 < frames.size()) {
              curveKey.outHandleFrame = static_cast<int64_t>(std::llround(outSpan));
              curveKey.outHandleValue = static_cast<float>(outSlope * outSpan);
            }
          }

          track.keys.push_back(curveKey);
          signatureParts.push_back(
              QStringLiteral("%1:%2:%3:%4:%5")
                  .arg(layer->id().toString(), property->getName(),
                       QString::number(curveKey.frame),
                       QString::number(curveKey.value, 'f', 6),
                       QString::number(static_cast<int>(interpolations[i]))));
        }

        totalKeyCount += static_cast<int>(track.keys.size());
        payload.bindings.push_back(CurveTrackBinding{layer->id(), property->getName()});
        payload.tracks.push_back(std::move(track));
      }
    }
  }

  payload.signature = signatureParts.join(QLatin1Char('|'));
  payload.summary =
      payload.tracks.empty()
          ? QStringLiteral("No editable numeric keyframes")
          : QStringLiteral("%1, %2")
                .arg(formatCurveTrackCountSummary(static_cast<int>(payload.tracks.size())))
                .arg(formatKeyframeCountSummary(totalKeyCount));
  return payload;
}

CurveEditorPayload collectCurveEditorSpeedPayload(
    const ArtifactCompositionPtr& composition,
    ArtifactLayerSelectionManager* selectionManager,
    const ArtifactTimelineTrackPainterView::PropertyChannelFilter filter,
    const QSet<QString>& selectedPropertyPaths = {})
{
  CurveEditorPayload payload;
  if (!composition || !selectionManager) {
    return payload;
  }

  const double fps = timelineFrameRateFallback(composition);

  const auto layers = selectedTimelineLayers(selectionManager);
  if (layers.isEmpty()) {
    payload.summary = QStringLiteral("Select a layer to continue");
    return payload;
  }

  QStringList signatureParts;
  int totalKeyCount = 0;

  for (const auto& layer : layers) {
    if (!layer) {
      continue;
    }

    const auto groups = layer->getLayerPropertyGroups();
    for (const auto& group : groups) {
      for (const auto& property : group.sortedProperties()) {
        if (!property || !property->isAnimatable()) {
          continue;
        }
        if (!timelinePropertyMatchesChannel(property->getName(), filter)) continue;
        if (!selectedPropertyPaths.isEmpty() &&
            !selectedPropertyPaths.contains(property->getName())) continue;

        const auto keyframes = property->getKeyFrames();
        if (keyframes.size() < 2) {
          continue;
        }

        QVector<double> frames;
        QVector<double> values;
        QVector<ArtifactCore::InterpolationType> interpolations;
        frames.reserve(static_cast<int>(keyframes.size()));
        values.reserve(static_cast<int>(keyframes.size()));
        interpolations.reserve(static_cast<int>(keyframes.size()));

        bool supported = true;
        for (const auto& keyframe : keyframes) {
          const QVariant value = keyframe.value;
          if (!value.canConvert<double>()) {
            supported = false;
            break;
          }
          frames.push_back(static_cast<double>(
              keyframe.time.rescaledTo(static_cast<int64_t>(std::round(fps)))));
          values.push_back(value.toDouble());
          interpolations.push_back(keyframe.interpolation);
        }

        if (!supported || frames.isEmpty()) {
          continue;
        }

        CurveTrack track;
        track.name = QStringLiteral("%1 / %2 (speed)")
                         .arg(layer->layerName())
                         .arg(property->metadata().displayLabel.isEmpty()
                                  ? property->getName()
                                  : property->metadata().displayLabel);
        track.color = curveTrackColorForKey(layer->id().toString() + QLatin1Char('/') +
                                            property->getName() + QStringLiteral("/speed"));
        track.visible = true;

        // CE-14: the same curveSpeedAt() the write-back solver uses, so the
        // number shown is exactly the number a drag solves for.
        std::vector<CurveKey> speedSourceKeys;
        speedSourceKeys.reserve(static_cast<size_t>(frames.size()));
        for (int i = 0; i < frames.size(); ++i) {
          CurveKey sourceKey;
          sourceKey.frame = static_cast<int64_t>(std::llround(frames[i]));
          sourceKey.value = static_cast<float>(values[i]);
          sourceKey.constant =
              interpolations[i] == ArtifactCore::InterpolationType::Constant;
          speedSourceKeys.push_back(sourceKey);
        }

        for (int i = 0; i < frames.size(); ++i) {
          CurveKey curveKey;
          curveKey.frame = speedSourceKeys[static_cast<size_t>(i)].frame;
          curveKey.value = curveSpeedAt(speedSourceKeys, i, fps);
          curveKey.inHandleFrame = 0;
          curveKey.outHandleFrame = 0;
          curveKey.inHandleValue = 0.0f;
          curveKey.outHandleValue = 0.0f;
          track.keys.push_back(curveKey);
          signatureParts.push_back(
              QStringLiteral("%1:%2:speed:%3:%4:%5")
                  .arg(layer->id().toString(), property->getName(),
                       QString::number(curveKey.frame),
                       QString::number(curveKey.value, 'f', 6),
                       QString::number(static_cast<int>(interpolations[i]))));
        }

        for (int i = 0; i < track.keys.size(); ++i) {
          auto& key = track.keys[i];
          if (key.value != key.value) {
            continue;
          }
          const double currentFrame = static_cast<double>(key.frame);
          const double prevFrame = (i > 0) ? static_cast<double>(track.keys[i - 1].frame)
                                           : currentFrame;
          const double nextFrame = (i + 1 < track.keys.size())
                                       ? static_cast<double>(track.keys[i + 1].frame)
                                       : currentFrame;
          const double prevValue = (i > 0) ? static_cast<double>(track.keys[i - 1].value)
                                           : static_cast<double>(key.value);
          const double nextValue = (i + 1 < track.keys.size())
                                       ? static_cast<double>(track.keys[i + 1].value)
                                       : static_cast<double>(key.value);

          const double inSpan = std::max(1.0, (currentFrame - prevFrame) / 3.0);
          const double outSpan = std::max(1.0, (nextFrame - currentFrame) / 3.0);
          const double inSlope =
              (currentFrame > prevFrame) ? ((static_cast<double>(key.value) - prevValue) /
                                            (currentFrame - prevFrame))
                                         : 0.0;
          const double outSlope =
              (nextFrame > currentFrame) ? ((nextValue - static_cast<double>(key.value)) /
                                            (nextFrame - currentFrame))
                                         : 0.0;

          key.inHandleFrame = -static_cast<int64_t>(std::llround(inSpan));
          key.outHandleFrame = static_cast<int64_t>(std::llround(outSpan));
          key.inHandleValue = static_cast<float>(-inSlope * inSpan);
          key.outHandleValue = static_cast<float>(outSlope * outSpan);
          key.smooth = true;
        }

        totalKeyCount += static_cast<int>(track.keys.size());
        payload.bindings.push_back(CurveTrackBinding{layer->id(), property->getName()});
        payload.tracks.push_back(std::move(track));
      }
    }
  }

  payload.signature = signatureParts.join(QLatin1Char('|'));
  payload.summary =
      payload.tracks.empty()
          ? QStringLiteral("No editable numeric keyframes")
          : QStringLiteral("%1, %2")
                .arg(formatCurveTrackCountSummary(static_cast<int>(payload.tracks.size())))
                .arg(formatKeyframeCountSummary(totalKeyCount));
  return payload;
}

bool applyCurveEditorMove(
    const ArtifactCompositionPtr& composition,
    const CurveTrackBinding& binding,
    const CurveTrack& track,
    const int keyIndex,
    const int64_t newFrame,
    const float newValue)
{
  if (!composition || binding.layerId.isNil() || keyIndex < 0 ||
      keyIndex >= static_cast<int>(track.keys.size())) {
    return false;
  }

  auto layer = composition->layerById(binding.layerId);
  if (!layer) {
    return false;
  }

  const auto property = findLayerPropertyByPath(layer, binding.propertyPath);
  if (!property) {
    return false;
  }
  if (!timelinePropertyAllowedByKeyingSet(binding.propertyPath)) {
    return false;
  }

  const CurveKey& oldKey = track.keys[keyIndex];
  const double fps = timelineFrameRateFallback(composition);
  const int64_t fpsInt =
      std::max<int64_t>(1, static_cast<int64_t>(std::llround(fps)));
  const RationalTime newTime(newFrame, fpsInt);

  const auto keyframes = property->getKeyFrames();
  // 厳密なRationalTime比較ではなくフレーム番号で照合する。
  // Gizmo側や過去データで別スケール(例: 29と30)で書かれたキーも拾う。
  const auto it = std::find_if(
      keyframes.cbegin(), keyframes.cend(),
      [&oldKey, fpsInt](const ArtifactCore::KeyFrame& keyframe) {
        return keyframe.time.rescaledTo(fpsInt) == oldKey.frame;
      });
  if (it == keyframes.cend()) {
    return false;
  }

  // 移動先に別キーがあれば上書きせず拒否する。
  // addKeyFrameは同時刻を上書きマージするため、無検査だと隣キーが消える。
  if (newFrame != oldKey.frame) {
    const bool collides = std::any_of(
        keyframes.cbegin(), keyframes.cend(),
        [&it, &newFrame, fpsInt](const ArtifactCore::KeyFrame& keyframe) {
          return (&keyframe != &(*it)) &&
                 keyframe.time.rescaledTo(fpsInt) == newFrame;
        });
    if (collides) {
      return false;
    }
  }

  const auto preservedKeyframe = *it;
  property->removeKeyFrame(preservedKeyframe.time);
  property->addKeyFrame(newTime, QVariant(newValue),
                        preservedKeyframe.interpolation, preservedKeyframe.cp1_x,
                        preservedKeyframe.cp1_y, preservedKeyframe.cp2_x,
                        preservedKeyframe.cp2_y, preservedKeyframe.roving);
  property->setKeyFrameAnchorAt(newTime, preservedKeyframe.anchor);
  property->setKeyFrameColorLabelAt(newTime, preservedKeyframe.colorLabel);
  property->setKeyFrameSoftAt(newTime, preservedKeyframe.soft);
  layer->setDirty(LayerDirtyFlag::Property);
  layer->changed();
  return true;
}

// CE-14: a Speed-graph key drag carries a target speed, not a property value.
// Solve the source keyframe value that reproduces that speed with the
// neighbouring keys fixed, then reuse the value-graph move path so the
// collision check, the undo snapshot and the property write stay identical.
bool applyCurveEditorSpeedMove(
    const ArtifactCompositionPtr& composition,
    const CurveTrackBinding& binding,
    const CurveTrack& speedTrack,
    const int keyIndex,
    const int64_t newFrame,
    const float targetSpeed)
{
  if (!composition || binding.layerId.isNil() || keyIndex < 0 ||
      keyIndex >= static_cast<int>(speedTrack.keys.size())) {
    return false;
  }

  auto layer = composition->layerById(binding.layerId);
  if (!layer) {
    return false;
  }
  const auto property = findLayerPropertyByPath(layer, binding.propertyPath);
  if (!property) {
    return false;
  }
  if (!timelinePropertyAllowedByKeyingSet(binding.propertyPath)) {
    return false;
  }

  const auto keyframes = property->getKeyFrames();
  if (keyframes.size() != speedTrack.keys.size()) {
    return false;
  }

  const double fps = timelineFrameRateFallback(composition);
  const int64_t fpsInt =
      std::max<int64_t>(1, static_cast<int64_t>(std::llround(fps)));

  std::vector<CurveKey> valueKeys;
  valueKeys.reserve(keyframes.size());
  for (const auto& keyframe : keyframes) {
    const QVariant value = keyframe.value;
    if (!value.canConvert<double>()) {
      return false;
    }
    CurveKey valueKey;
    valueKey.frame = keyframe.time.rescaledTo(fpsInt);
    valueKey.value = static_cast<float>(value.toDouble());
    valueKey.constant =
        keyframe.interpolation == ArtifactCore::InterpolationType::Constant;
    valueKeys.push_back(valueKey);
  }

  // Solve against the post-move frame layout so a horizontal drag keeps the
  // speed the user is holding while the key retimes.
  std::vector<CurveKey> solveKeys = valueKeys;
  solveKeys[static_cast<size_t>(keyIndex)].frame = newFrame;
  float solvedValue = 0.0f;
  if (!solveCurveKeyValueForSpeed(solveKeys, keyIndex, targetSpeed, fps,
                                  solvedValue)) {
    return false;
  }

  CurveTrack valueTrack;
  valueTrack.name = speedTrack.name;
  valueTrack.color = speedTrack.color;
  valueTrack.visible = true;
  // Original frames: applyCurveEditorMove locates the property keyframe by
  // the pre-move frame while writing the new frame/value.
  valueTrack.keys = valueKeys;
  return applyCurveEditorMove(composition, binding, valueTrack, keyIndex,
                              newFrame, solvedValue);
}

bool applyCurveEditorTrackToProperty(
    const ArtifactCompositionPtr& composition, const CurveTrackBinding& binding,
    const CurveTrack& track)
{
  if (!composition || binding.layerId.isNil() || track.keys.empty()) {
    return false;
  }

  auto layer = composition->layerById(binding.layerId);
  if (!layer) {
    return false;
  }

  const auto property = findLayerPropertyByPath(layer, binding.propertyPath);
  if (!property) {
    return false;
  }
  if (!timelinePropertyAllowedByKeyingSet(binding.propertyPath)) {
    return false;
  }

  const auto originalKeyframes = property->getKeyFrames();
  if (originalKeyframes.size() != track.keys.size()) {
    return false;
  }

  const double fps = timelineFrameRateFallback(composition);
  std::vector<ArtifactCore::KeyFrame> updatedKeyframes = originalKeyframes;
  for (int i = 0; i < static_cast<int>(track.keys.size()); ++i) {
    const auto& trackKey = track.keys[static_cast<size_t>(i)];
    auto& keyframe = updatedKeyframes[static_cast<size_t>(i)];
    keyframe.time = RationalTime(
        trackKey.frame, static_cast<int64_t>(std::llround(fps)));
    keyframe.value = QVariant(trackKey.value);
  }

  for (int i = 0; i + 1 < static_cast<int>(track.keys.size()); ++i) {
    const auto& current = track.keys[static_cast<size_t>(i)];
    const auto& next = track.keys[static_cast<size_t>(i + 1)];
    auto& keyframe = updatedKeyframes[static_cast<size_t>(i)];

    if (current.constant) {
      keyframe.interpolation = ArtifactCore::InterpolationType::Constant;
      continue;
    }

    const double dt = std::max<int64_t>(1, next.frame - current.frame);
    const double dv = static_cast<double>(next.value) - current.value;
    const bool bezierSegment = current.smooth || next.smooth;

    if (!bezierSegment) {
      if (keyframe.interpolation == ArtifactCore::InterpolationType::Bezier) {
        keyframe.interpolation = ArtifactCore::InterpolationType::Linear;
      }
      keyframe.cp1_x = 0.42f;
      keyframe.cp1_y = 0.0f;
      keyframe.cp2_x = 0.58f;
      keyframe.cp2_y = 1.0f;
      continue;
    }

    keyframe.interpolation = ArtifactCore::InterpolationType::Bezier;
    keyframe.cp1_x = static_cast<float>(
        std::clamp(static_cast<double>(current.outHandleFrame) / dt, 0.0, 1.0));
    keyframe.cp2_x = static_cast<float>(
        std::clamp(1.0 + static_cast<double>(next.inHandleFrame) / dt, 0.0, 1.0));
    if (std::abs(dv) > 1e-6) {
      keyframe.cp1_y = static_cast<float>(current.outHandleValue / dv);
      keyframe.cp2_y = static_cast<float>(1.0 + next.inHandleValue / dv);
    } else {
      keyframe.cp1_y = 0.0f;
      keyframe.cp2_y = 1.0f;
    }
  }

  property->clearKeyFrames();
  for (const auto& keyframe : updatedKeyframes) {
    property->addKeyFrame(keyframe.time, keyframe.value, keyframe.interpolation,
                          keyframe.cp1_x, keyframe.cp1_y, keyframe.cp2_x,
                          keyframe.cp2_y, keyframe.roving);
    property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
    property->setKeyFrameColorLabelAt(keyframe.time, keyframe.colorLabel);
    property->setKeyFrameSoftAt(keyframe.time, keyframe.soft);
  }
  layer->setDirty(LayerDirtyFlag::Property);
  layer->changed();
  return true;
}

bool curveTrackEqualsForWriteback(const CurveTrack& a, const CurveTrack& b)
{
  if (a.keys.size() != b.keys.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.keys.size(); ++i) {
    const auto& ka = a.keys[i];
    const auto& kb = b.keys[i];
    if (ka.frame != kb.frame || ka.value != kb.value ||
        ka.inHandleFrame != kb.inHandleFrame ||
        ka.inHandleValue != kb.inHandleValue ||
        ka.outHandleFrame != kb.outHandleFrame ||
        ka.outHandleValue != kb.outHandleValue ||
        ka.smooth != kb.smooth ||
        ka.constant != kb.constant ||
        ka.brokenTangents != kb.brokenTangents) {
      return false;
    }
  }
  return true;
}

// CE-1: Tangent/handle edits live only in the widget tracks. Write back
// tracks that differ from the cached copy so they persist on the property
// and are captured by the surrounding undo snapshot. Key moves are skipped
// because applyCurveEditorMove already handled them (cache stays in sync).
int writeBackCurveEditorTangentEdits(
    const ArtifactCompositionPtr& composition,
    const QVector<CurveTrackBinding>& bindings,
    std::vector<CurveTrack>& cachedTracks,
    const std::vector<CurveTrack>& widgetTracks)
{
  if (!composition) {
    return 0;
  }
  int written = 0;
  const int count = std::min<int>({static_cast<int>(bindings.size()),
                                  static_cast<int>(cachedTracks.size()),
                                  static_cast<int>(widgetTracks.size())});
  for (int i = 0; i < count; ++i) {
    if (curveTrackEqualsForWriteback(widgetTracks[i], cachedTracks[i])) {
      continue;
    }
    if (applyCurveEditorTrackToProperty(composition, bindings[i], widgetTracks[i])) {
      cachedTracks[i] = widgetTracks[i];
      ++written;
    }
  }
  return written;
}

// CE-3/CE-5: sync key insertions and removals from the widget tracks to
// the properties. The cached tracks mirror the properties, so frame-set
// diffs against the cache identify inserted and removed keys.
int writeBackCurveEditorStructureDiffs(
    const ArtifactCompositionPtr& composition,
    const QVector<CurveTrackBinding>& bindings,
    std::vector<CurveTrack>& cachedTracks,
    const std::vector<CurveTrack>& widgetTracks)
{
  if (!composition) {
    return 0;
  }
  int written = 0;
  const double fps = timelineFrameRateFallback(composition);
  const int64_t fpsInt = static_cast<int64_t>(std::llround(fps));
  const int count = std::min<int>({static_cast<int>(bindings.size()),
                                  static_cast<int>(cachedTracks.size()),
                                  static_cast<int>(widgetTracks.size())});
  for (int i = 0; i < count; ++i) {
    if (curveTrackEqualsForWriteback(widgetTracks[i], cachedTracks[i])) {
      continue;
    }
    const auto& binding = bindings[i];
    auto layer = composition->layerById(binding.layerId);
    if (!layer) {
      continue;
    }
    const auto property = findLayerPropertyByPath(layer, binding.propertyPath);
    if (!property) {
      continue;
    }
    if (!timelinePropertyAllowedByKeyingSet(binding.propertyPath)) {
      continue;
    }

    QSet<int64_t> cachedFrames;
    for (const auto& key : cachedTracks[i].keys) {
      cachedFrames.insert(key.frame);
    }
    QSet<int64_t> widgetFrames;
    for (const auto& key : widgetTracks[i].keys) {
      widgetFrames.insert(key.frame);
    }

    // Removals: frames present in the cache but missing from the widget.
    // 別スケールで書かれたキーも拾えるよう、格納時刻をフレーム番号で照合する。
    const auto storedKeyframes = property->getKeyFrames();
    for (const int64_t frame : cachedFrames) {
      if (!widgetFrames.contains(frame)) {
        const auto stored = std::find_if(
            storedKeyframes.cbegin(), storedKeyframes.cend(),
            [frame, fpsInt](const ArtifactCore::KeyFrame& keyframe) {
              return keyframe.time.rescaledTo(fpsInt) == frame;
            });
        if (stored != storedKeyframes.cend()) {
          property->removeKeyFrame(stored->time);
        }
      }
    }
    // Insertions: frames present in the widget but missing from the cache.
    const auto afterRemovals = property->getKeyFrames();
    for (const int64_t frame : widgetFrames) {
      if (!cachedFrames.contains(frame)) {
        const bool exists = std::any_of(
            afterRemovals.cbegin(), afterRemovals.cend(),
            [frame, fpsInt](const ArtifactCore::KeyFrame& keyframe) {
              return keyframe.time.rescaledTo(fpsInt) == frame;
            });
        if (exists) {
          continue;
        }
        const auto it = std::find_if(
            widgetTracks[i].keys.begin(), widgetTracks[i].keys.end(),
            [frame](const CurveKey& key) { return key.frame == frame; });
        if (it != widgetTracks[i].keys.end()) {
          const RationalTime time(frame, fpsInt);
          property->addKeyFrame(time, QVariant(it->value),
                                ArtifactCore::InterpolationType::Bezier,
                                0.42f, 0.0f, 0.58f, 1.0f, false);
        }
      }
    }

    // Counts now match; let the tangent write-back pass sync the rest.
    if (applyCurveEditorTrackToProperty(composition, binding, widgetTracks[i])) {
      cachedTracks[i] = widgetTracks[i];
      ++written;
    } else {
      layer->changed();
      cachedTracks[i] = widgetTracks[i];
      ++written;
    }
  }
  return written;
}

KeyframeNavigationState collectKeyframeNavigationState(
    const ArtifactCompositionPtr& composition,
    ArtifactLayerSelectionManager* selectionManager,
    const qint64 currentFrame)
{
  KeyframeNavigationState state;
  if (selectionManager) {
    const auto layers = selectedTimelineLayers(selectionManager);
    state.selectedLayerCount = layers.size();
  }
  state.currentFrame = currentFrame;
  const auto frames = collectSelectedKeyframeFrames(composition, selectionManager);
  state.totalFrames = frames.size();
  if (frames.isEmpty()) {
    return state;
  }

  state.currentFrameHasKeyframe = std::binary_search(
      frames.cbegin(), frames.cend(), currentFrame);

  for (const qint64 frame : frames) {
    if (frame < currentFrame) {
      state.previousKeyframe = frame;
    } else if (frame > currentFrame) {
      state.nextKeyframe = frame;
      break;
    }
  }

  if (state.currentFrameHasKeyframe) {
    state.nearestKeyframe = currentFrame;
    state.nearestKeyframeDelta = 0;
  } else if (state.previousKeyframe >= 0 && state.nextKeyframe >= 0) {
    const qint64 previousDelta = currentFrame - state.previousKeyframe;
    const qint64 nextDelta = state.nextKeyframe - currentFrame;
    if (previousDelta <= nextDelta) {
      state.nearestKeyframe = state.previousKeyframe;
      state.nearestKeyframeDelta = -previousDelta;
    } else {
      state.nearestKeyframe = state.nextKeyframe;
      state.nearestKeyframeDelta = nextDelta;
    }
  } else if (state.previousKeyframe >= 0) {
    state.nearestKeyframe = state.previousKeyframe;
    state.nearestKeyframeDelta = state.previousKeyframe - currentFrame;
  } else if (state.nextKeyframe >= 0) {
    state.nearestKeyframe = state.nextKeyframe;
    state.nearestKeyframeDelta = state.nextKeyframe - currentFrame;
  }
  return state;
}

QString formatKeyframeNavigationText(const KeyframeNavigationState& state)
{
  if (state.selectedLayerCount <= 0) {
    return QStringLiteral("Keys: - | Select a layer");
  }

  if (state.totalFrames <= 0) {
    return state.selectedLayerCount == 1
               ? QStringLiteral("Keys: 0 | Selected layer has no keyframes")
               : QStringLiteral("Keys: 0 | Selected layers have no keyframes");
  }

  const QString currentMark =
      state.currentFrameHasKeyframe ? QStringLiteral("On keyframe")
                                    : QStringLiteral("Between keys");
  const QString previousMark =
      state.previousKeyframe >= 0
          ? QStringLiteral("F%1 (%2)")
                .arg(state.previousKeyframe)
                .arg(state.currentFrame >= 0
                         ? QString::number(state.currentFrame - state.previousKeyframe)
                         : QStringLiteral("-"))
          : QStringLiteral("-");
  const QString nextMark =
      state.nextKeyframe >= 0
          ? QStringLiteral("F%1 (+%2)")
                .arg(state.nextKeyframe)
                .arg(state.currentFrame >= 0
                         ? QString::number(state.nextKeyframe - state.currentFrame)
                         : QStringLiteral("-"))
          : QStringLiteral("-");
  const QString nearestMark =
      state.nearestKeyframe >= 0
          ? (state.nearestKeyframeDelta == 0
                 ? QStringLiteral("F%1 (current)").arg(state.nearestKeyframe)
                 : QStringLiteral("F%1 (%2)")
                       .arg(state.nearestKeyframe)
                       .arg(QString::number(state.nearestKeyframeDelta)))
          : QStringLiteral("-");

  return QStringLiteral("Keys: %1 | Scope: %2 layer(s) | Frame: %3 | Nearest: %6 | Prev: %4 | Next: %5")
      .arg(state.totalFrames)
      .arg(state.selectedLayerCount)
      .arg(currentMark)
      .arg(previousMark)
      .arg(nextMark)
      .arg(nearestMark);
}

QString formatKeyframeCountSummary(const int count) {
  return count == 1 ? QStringLiteral("1 keyframe")
                    : QStringLiteral("%1 keyframes").arg(count);
}

QString formatCurveTrackCountSummary(const int count) {
  return count == 1 ? QStringLiteral("1 curve track")
                    : QStringLiteral("%1 curve tracks").arg(count);
}

QString formatRecentLayersText(const QStringList& recentLayerNames)
{
  if (recentLayerNames.isEmpty()) {
    return QStringLiteral("Recent: -");
  }

  return QStringLiteral("Recent: %1").arg(recentLayerNames.join(QStringLiteral(", ")));
}

void pushRecentLayerName(QStringList& recentLayerNames, const QString& layerName)
{
  const QString trimmed = layerName.trimmed();
  if (trimmed.isEmpty()) {
    return;
  }

  recentLayerNames.removeAll(trimmed);
  recentLayerNames.prepend(trimmed);
  while (recentLayerNames.size() > 3) {
    recentLayerNames.removeLast();
  }
}

class HeaderSeekFilter final : public QObject {
public:
  HeaderSeekFilter(ArtifactTimelineTrackPainterView *trackView,
                   ArtifactTimelineScrubBar *scrubBar,
                   std::function<void(double)> seekCallback,
                   QObject *parent = nullptr)
      : QObject(parent), trackView_(trackView), scrubBar_(scrubBar),
        seekCallback_(std::move(seekCallback)) {}

  void setDebugCallback(std::function<void(const QString&)> callback) {
    debugCallback_ = std::move(callback);
  }

protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    if (!trackView_ || !scrubBar_) {
      return QObject::eventFilter(watched, event);
    }
    if (event->type() != QEvent::MouseButtonPress &&
        event->type() != QEvent::MouseMove &&
        event->type() != QEvent::MouseButtonRelease) {
      return QObject::eventFilter(watched, event);
    }

    auto *mouseEvent = dynamic_cast<QMouseEvent *>(event);
    auto *sourceWidget = qobject_cast<QWidget *>(watched);
    if (!mouseEvent || !sourceWidget) {
      return QObject::eventFilter(watched, event);
    }

    if (event->type() == QEvent::MouseButtonPress &&
        mouseEvent->button() != Qt::LeftButton) {
      reservedClickCandidate_ = false;
      reservedClickSource_ = nullptr;
      return QObject::eventFilter(watched, event);
    }
    if (event->type() == QEvent::MouseMove &&
        !(mouseEvent->buttons() & Qt::LeftButton)) {
      seeking_ = false;
      seekSource_ = nullptr;
      reservedClickCandidate_ = false;
      reservedClickSource_ = nullptr;
      return QObject::eventFilter(watched, event);
    }

    if (!trackView_ || !scrubBar_) {
      return QObject::eventFilter(watched, event);
    }

    const double frameMax =
        std::max(1.0, timelineFrameMax(trackView_->durationFrames()));
    const auto seekFromHeaderWidget = [&](QWidget *widget,
                                          const QPoint &pos) -> double {
      const QRect widgetRect = widget->rect();
      if (widgetRect.isEmpty()) {
        return 0.0;
      }

      const int localX = std::clamp(pos.x(), widgetRect.left(), widgetRect.right());
      const double normalized =
          static_cast<double>(localX - widgetRect.left()) /
          std::max(1.0, static_cast<double>(widgetRect.width() - 1));
      const double frame =
          normalized * std::max(0.0, trackView_->durationFrames());
      return std::clamp(frame, 0.0, frameMax);
    };

    if (event->type() == QEvent::MouseButtonRelease) {
      const bool reservedClick = reservedClickCandidate_ &&
                                 reservedClickSource_ == sourceWidget &&
                                 mouseEvent->button() == Qt::LeftButton;
      const int dragDistance =
          reservedClick ? (sourceWidget->mapToGlobal(mouseEvent->pos()) -
                           reservedPressGlobalPos_)
                              .manhattanLength()
                        : 0;

      if (mouseEvent->button() == Qt::LeftButton) {
        seeking_ = false;
        seekSource_ = nullptr;
      }

      reservedClickCandidate_ = false;
      reservedClickSource_ = nullptr;

      if (reservedClick && dragDistance <= kReservedClickDragThresholdPx) {
        const double clamped =
            seekFromHeaderWidget(sourceWidget, mouseEvent->pos());
        const int frame = static_cast<int>(std::round(clamped));
        trackView_->setCurrentFrame(clamped);
        scrubBar_->setCurrentFrame(FramePosition(frame));
        scrubBar_->setVisualFrame(clamped);
        if (seekCallback_) {
          seekCallback_(clamped);
        }
        
        if (debugCallback_) {
          debugCallback_(QStringLiteral("Playhead: %1 (Seek)").arg(frame));
        }

        event->accept();
        return true;
      }

      return QObject::eventFilter(watched, event);
    }

    if (event->type() == QEvent::MouseMove && reservedClickCandidate_ &&
        reservedClickSource_ == sourceWidget) {
      const int dragDistance = (sourceWidget->mapToGlobal(mouseEvent->pos()) -
                                reservedPressGlobalPos_)
                                   .manhattanLength();
      if (dragDistance > kReservedClickDragThresholdPx) {
        reservedClickCandidate_ = false;
        reservedClickSource_ = nullptr;
      }
      return QObject::eventFilter(watched, event);
    }

    if (event->type() == QEvent::MouseMove &&
        (!seeking_ || seekSource_ != sourceWidget)) {
      return QObject::eventFilter(watched, event);
    }
    double clamped = 0.0;

    if (event->type() == QEvent::MouseButtonPress &&
        isReservedRangeInteraction(sourceWidget, mouseEvent->pos())) {
      seeking_ = false;
      seekSource_ = nullptr;
      reservedClickCandidate_ = true;
      reservedClickSource_ = sourceWidget;
      reservedPressGlobalPos_ = sourceWidget->mapToGlobal(mouseEvent->pos());
      return QObject::eventFilter(watched, event);
    }
    reservedClickCandidate_ = false;
    reservedClickSource_ = nullptr;
    clamped = seekFromHeaderWidget(sourceWidget, mouseEvent->pos());

    seeking_ = true;
    seekSource_ = sourceWidget;
    const int frame = static_cast<int>(std::round(clamped));

    trackView_->setCurrentFrame(clamped);
    scrubBar_->setCurrentFrame(FramePosition(frame));
    scrubBar_->setVisualFrame(clamped);
    if (seekCallback_) {
      seekCallback_(clamped);
    }

    if (debugCallback_) {
      debugCallback_(QStringLiteral("Playhead: %1 (Scrubbing)").arg(frame));
    }

    event->accept();
    return true;
  }

private:
  static bool isReservedRangeInteraction(QWidget *widget, const QPoint &pos) {
    if (auto *navigator =
            dynamic_cast<ArtifactTimelineNavigatorWidget *>(widget)) {
      return isHandleInteraction(pos, navigator->width(), navigator->height(),
                                 navigator->startValue(),
                                 navigator->endValue());
    }
    if (auto *workArea = dynamic_cast<WorkAreaControl *>(widget)) {
      return isHandleInteraction(pos, workArea->width(), workArea->height(),
                                 workArea->startValue(), workArea->endValue()) ||
             isRangeBodyInteraction(pos, workArea->width(), workArea->height(),
                                    workArea->startValue(), workArea->endValue());
    }
    return false;
  }

  static bool isHandleInteraction(const QPoint &pos, const int width,
                                  const int height, const float start,
                                  const float end) {
    // Match ArtifactTimelineNavigatorWidget's painted and interactive geometry.
    // A narrower reservation lets HeaderSeekFilter steal edge presses.
    const int handleHalfW = 7;
    const int handleW = handleHalfW * 2;
    const int usableWidth = std::max(1, width - handleW);
    const int x1 = handleHalfW + static_cast<int>(start * usableWidth);
    const int x2 = handleHalfW + static_cast<int>(end * usableWidth);

    const QRect leftHandleRect(x1 - handleHalfW, 0, handleW, height);
    const QRect rightHandleRect(x2 - handleHalfW, 0, handleW, height);
    return leftHandleRect.contains(pos) || rightHandleRect.contains(pos);
  }

  static bool isRangeBodyInteraction(const QPoint &pos, const int width,
                                     const int height, const float start,
                                     const float end) {
    const int handleHalfW = 6;
    const int handleW = handleHalfW * 2;
    const int usableWidth = std::max(1, width - handleW);
    const int x1 = handleHalfW + static_cast<int>(start * usableWidth);
    const int x2 = handleHalfW + static_cast<int>(end * usableWidth);
    const QRect rangeRect(x1 + handleHalfW, 0, std::max(0, x2 - x1 - handleW),
                          height);
    return rangeRect.contains(pos);
  }

  ArtifactTimelineTrackPainterView *trackView_ = nullptr;
  ArtifactTimelineScrubBar *scrubBar_ = nullptr;
  std::function<void(double)> seekCallback_;
  bool seeking_ = false;
  QWidget *seekSource_ = nullptr;
  bool reservedClickCandidate_ = false;
  QWidget *reservedClickSource_ = nullptr;
  QPoint reservedPressGlobalPos_;
  std::function<void(const QString&)> debugCallback_;
  static constexpr int kReservedClickDragThresholdPx = 4;
};

class HeaderScrollFilter final : public QObject {
public:
  HeaderScrollFilter(ArtifactTimelineTrackPainterView *trackView,
                     std::function<void(double)> horizontalOffsetSync,
                     QObject *parent = nullptr)
      : QObject(parent), trackView_(trackView),
        horizontalOffsetSync_(std::move(horizontalOffsetSync)) {}

protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    if (!trackView_) {
      return QObject::eventFilter(watched, event);
    }

    auto *widget = qobject_cast<QWidget *>(watched);
    if (!widget) {
      return QObject::eventFilter(watched, event);
    }

    switch (event->type()) {
    case QEvent::Wheel: {
      auto *wheelEvent = static_cast<QWheelEvent *>(event);
      if (wheelEvent->modifiers() & Qt::ControlModifier) {
        return QObject::eventFilter(watched, event);
      }

      const bool wantsHorizontal =
          (wheelEvent->modifiers() & Qt::ShiftModifier);

      if (wantsHorizontal) {
        int delta = wheelScrollDelta(wheelEvent, true);
        if (delta == 0) {
          delta = wheelScrollDelta(wheelEvent, false);
        }
        if (delta != 0) {
          const double offset = trackView_->horizontalOffset() - delta;
          if (horizontalOffsetSync_) {
            horizontalOffsetSync_(offset);
          } else {
            trackView_->setHorizontalOffset(offset);
          }
          event->accept();
          return true;
        }
      }

      int delta = wheelScrollDelta(wheelEvent, false);
      if (delta == 0) {
        delta = wheelScrollDelta(wheelEvent, true);
      }
      if (delta != 0) {
        trackView_->setVerticalOffset(
            std::max(0.0, trackView_->verticalOffset() - delta));
        event->accept();
        return true;
      }

      return QObject::eventFilter(watched, event);
    }
    case QEvent::MouseButtonPress: {
      auto *mouseEvent = static_cast<QMouseEvent *>(event);
      if (mouseEvent->button() != Qt::MiddleButton) {
        return QObject::eventFilter(watched, event);
      }
      panning_ = true;
      lastGlobalPos_ = mouseEvent->globalPosition().toPoint();
      widget->setCursor(Qt::ClosedHandCursor);
      event->accept();
      return true;
    }
    case QEvent::MouseMove: {
      auto *mouseEvent = static_cast<QMouseEvent *>(event);
      if (!panning_ || !(mouseEvent->buttons() & Qt::MiddleButton)) {
        return QObject::eventFilter(watched, event);
      }
      const QPoint currentGlobalPos = mouseEvent->globalPosition().toPoint();
      const QPoint delta = currentGlobalPos - lastGlobalPos_;
      lastGlobalPos_ = currentGlobalPos;
      const double offset = trackView_->horizontalOffset() - delta.x();
      if (horizontalOffsetSync_) {
        horizontalOffsetSync_(offset);
      } else {
        trackView_->setHorizontalOffset(offset);
      }
      trackView_->setVerticalOffset(
          std::max(0.0, trackView_->verticalOffset() - delta.y()));
      event->accept();
      return true;
    }
    case QEvent::MouseButtonRelease: {
      auto *mouseEvent = static_cast<QMouseEvent *>(event);
      if (mouseEvent->button() != Qt::MiddleButton) {
        return QObject::eventFilter(watched, event);
      }
      panning_ = false;
      widget->unsetCursor();
      event->accept();
      return true;
    }
    default:
      break;
    }

    return QObject::eventFilter(watched, event);
  }

private:
  ArtifactTimelineTrackPainterView *trackView_ = nullptr;
  std::function<void(double)> horizontalOffsetSync_;
  bool panning_ = false;
  QPoint lastGlobalPos_;
};

class LeftHeaderPriorityFilter final : public QObject {
public:
  LeftHeaderPriorityFilter(QWidget *host, QWidget *timecode, QWidget *searchBar,
                           QWidget *switches, QObject *parent = nullptr)
      : QObject(parent), host_(host), timecode_(timecode),
        searchBar_(searchBar), switches_(switches) {
    if (searchBar_) {
      searchPreferredWidth_ =
          std::max(searchBar_->width(), searchBar_->sizeHint().width());
      searchMinimumWidth_ = std::max(220, searchBar_->minimumSizeHint().width());
    }
  }

  void sync() {
    if (!host_ || !timecode_ || !searchBar_ || !switches_) {
      return;
    }

    auto *layout = qobject_cast<QHBoxLayout *>(host_->layout());
    const int spacing = layout ? layout->spacing() : 0;
    const QMargins margins = layout ? layout->contentsMargins() : QMargins();
    const int availableWidth =
        std::max(0, host_->width() - margins.left() - margins.right());

    int mandatoryWidth = 0;
    int mandatoryCount = 0;
    if (layout) {
      for (int i = 0; i < layout->count(); ++i) {
        QWidget *widget = layout->itemAt(i)->widget();
        if (!widget || widget == searchBar_ || widget == switches_ ||
            !widget->isVisibleTo(host_)) {
          continue;
        }
        mandatoryWidth += std::max(widget->minimumSizeHint().width(),
                                   widget->sizeHint().width());
        ++mandatoryCount;
      }
    }
    const int switchesWidth = std::max(switches_->minimumSizeHint().width(),
                                       switches_->sizeHint().width());
    const int mandatorySpacing = spacing * std::max(0, mandatoryCount - 1);
    const int baseWidth = mandatoryWidth + mandatorySpacing;

    // The overflow menu must remain reachable even in a narrow dock.
    const int reservedForSwitches = spacing + switchesWidth;
    const bool showSearch =
        availableWidth >= baseWidth + reservedForSwitches + spacing +
                              searchMinimumWidth_;

    timecode_->setVisible(true);
    searchBar_->setVisible(showSearch);
    switches_->setVisible(true);

    if (!showSearch) {
      return;
    }

    const int maxSearchWidth =
        std::max(searchMinimumWidth_, availableWidth - baseWidth - spacing -
                                          reservedForSwitches);
    searchBar_->setFixedWidth(
        std::clamp(maxSearchWidth, searchMinimumWidth_, searchPreferredWidth_));
  }

protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    Q_UNUSED(watched);
    switch (event->type()) {
    case QEvent::Resize:
    case QEvent::LayoutRequest:
    case QEvent::Show:
      sync();
      break;
    default:
      break;
    }
    return QObject::eventFilter(watched, event);
  }

private:
  QWidget *host_ = nullptr;
  QWidget *timecode_ = nullptr;
  QWidget *searchBar_ = nullptr;
  QWidget *switches_ = nullptr;
  int searchPreferredWidth_ = 260;
  int searchMinimumWidth_ = 220;
};

class ViewportResizeFilter final : public QObject {
public:
  ViewportResizeFilter(QWidget *context, std::function<void()> callback,
                       QObject *parent = nullptr)
      : QObject(parent), context_(context), callback_(std::move(callback)) {}

protected:
  bool eventFilter(QObject *, QEvent *event) override {
    if (event->type() == QEvent::Resize && !updating_) {
      const auto *resize = static_cast<const QResizeEvent *>(event);
      // 高さだけの変化は水平マッピングに影響しない。幅が変わるときだけ
      // コールバックを呼ぶことで、レイアウトの僅かな揺れで全クリップ幅が
      // 再スケールされるのを防ぐ。
      if (resize->oldSize().width() != resize->size().width()) {
        // 同期的にコールバックを呼び出し、次の描画前にオフセットを確定させる。
        // callback_ が可視範囲を再配置してビューポートが再リサイズされた
        // 場合、updating_ ガードにより再帰を防止する。
        updating_ = true;
        callback_();
        updating_ = false;
      }
    }
    return false;
  }

private:
  QWidget *context_;
  std::function<void()> callback_;
  bool updating_ = false;
};


class TimelineStatusClickFilter final : public QObject {
public:
  TimelineStatusClickFilter(QLabel *label, std::function<void()> callback,
                            QObject *parent = nullptr)
      : QObject(parent), label_(label), callback_(std::move(callback)) {}

protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    if (watched != label_ || !callback_) {
      return QObject::eventFilter(watched, event);
    }
    if (event->type() != QEvent::MouseButtonRelease) {
      return QObject::eventFilter(watched, event);
    }
    auto *mouseEvent = dynamic_cast<QMouseEvent *>(event);
    if (!mouseEvent || mouseEvent->button() != Qt::LeftButton) {
      return QObject::eventFilter(watched, event);
    }
    callback_();
    return true;
  }

private:
  QLabel *label_ = nullptr;
  std::function<void()> callback_;
};

class SearchStatusClickFilter final : public QObject {
public:
  SearchStatusClickFilter(QLabel *label, std::function<void()> nextCallback,
                          std::function<void()> prevCallback,
                          QObject *parent = nullptr)
      : QObject(parent), label_(label), nextCallback_(std::move(nextCallback)),
        prevCallback_(std::move(prevCallback)) {}

protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    if (watched != label_) {
      return QObject::eventFilter(watched, event);
    }
    if (event->type() != QEvent::MouseButtonRelease) {
      return QObject::eventFilter(watched, event);
    }
    auto *mouseEvent = dynamic_cast<QMouseEvent *>(event);
    if (!mouseEvent) {
      return QObject::eventFilter(watched, event);
    }
    if (mouseEvent->button() == Qt::LeftButton && nextCallback_) {
      nextCallback_();
      return true;
    }
    if (mouseEvent->button() == Qt::RightButton && prevCallback_) {
      prevCallback_();
      return true;
    }
    return QObject::eventFilter(watched, event);
  }

private:
  QLabel *label_ = nullptr;
  std::function<void()> nextCallback_;
  std::function<void()> prevCallback_;
};
} // namespace

// ===== ArtifactTimelineWidget Implementation =====

W_OBJECT_IMPL(ArtifactTimelineWidget)

class ArtifactTimelineWidget::Impl {
private:
public:
  Impl();
  ~Impl();
  ArtifactTimelineBottomLabel *timelineLabel_ = nullptr;
   ArtifactTimelineSearchBarWidget *searchBar_ = nullptr;
  QShortcut* focusSearchShortcut_ = nullptr;
  QShortcut* clearSearchShortcut_ = nullptr;
  QShortcut* selectionToolShortcut_ = nullptr;
  QShortcut* handToolShortcut_ = nullptr;
  QShortcut* zoomToolShortcut_ = nullptr;
  QShortcut* rotateToolShortcut_ = nullptr;
  QShortcut* slideToolShortcut_ = nullptr;
  std::size_t shortcutListenerToken_ = 0;
  QLabel *searchStatusLabel_ = nullptr;
  QLabel *keyframeStatusLabel_ = nullptr;
  QLabel *inputSurfaceStatusLabel_ = nullptr;
  QToolButton *easingLabButton_ = nullptr;
  QToolButton *keyPatternButton_ = nullptr;
  QToolButton *keyframeEaseInButton_ = nullptr;
  QToolButton *keyframeEaseOutButton_ = nullptr;
  QToolButton *keyframeEaseInOutButton_ = nullptr;
  QToolButton *keyframeEaseCopyButton_ = nullptr;
  QToolButton *keyframeEasePasteButton_ = nullptr;
  QLabel *currentLayerLabel_ = nullptr;
  QLabel *recentLayerLabel_ = nullptr;
  QLabel *frameSummaryLabel_ = nullptr;
  QLabel *zoomSummaryLabel_ = nullptr;
  QLabel *selectionSummaryLabel_ = nullptr;
  ArtifactLayerTimelinePanelWrapper *layerTimelinePanel_ = nullptr;
  QWidget *layerTimelinePanelSurface_ = nullptr;
  ArtifactTimelineTrackPainterView *painterTrackView_ = nullptr;
  QWidget *timelinePainterPage_ = nullptr;
  ArtifactDiligentTimelineRenderWindow *gpuTimelineWindow_ = nullptr;
  QWidget *gpuTimelineContainer_ = nullptr;
  QWidget *timelineGpuPage_ = nullptr;
  bool gpuTimelinePreviewEnabled_ = false;
  bool gpuTimelineSnapshotPending_ = false;
  quint64 gpuTimelineSnapshotGeneration_ = 0;
  quint64 gpuTimelineStaticSnapshotGeneration_ = 0;
  std::chrono::steady_clock::time_point lastGpuTimelineSnapshot_{};
  QTimer *gpuTimelineSnapshotTimer_ = nullptr;
  // GPU static cache: rows, grid, clips and markers. Reused while geometry
  // and timelineVisualRevision() are unchanged; the dynamic tail (passing-
  // frame emphasis plus playhead) is rebuilt every tick.
  struct GpuTimelineStaticCache {
    bool valid = false;
    double ppf = 0.0;
    double hOff = 0.0;
    double vOff = 0.0;
    int vpW = 0;
    int vpH = 0;
    quint64 revision = 0;
    QString excludedDragClipId;
    bool keyframePreview = false;
  };
  GpuTimelineStaticCache gpuTimelineStatic_;
  bool gpuTimelineDynamicValid_ = false;
  double gpuTimelineDynamicFrame_ = 0.0;
  double gpuTimelineDynamicPpf_ = 0.0;
  double gpuTimelineDynamicHOff_ = 0.0;
  double gpuTimelineDynamicVOff_ = 0.0;
  int gpuTimelineDynamicVpW_ = 0;
  int gpuTimelineDynamicVpH_ = 0;
  quint64 gpuTimelineDynamicRevision_ = 0;
  QString gpuTimelineDynamicDragClipId_;
  double gpuTimelineDynamicDragStart_ = 0.0;
  double gpuTimelineDynamicDragDuration_ = 0.0;
  int gpuTimelineDynamicDragTrack_ = -1;
  bool gpuTimelineDynamicKeyframePreview_ = false;
  ArtifactCurveEditorWidget *curveEditor_ = nullptr;
  ArtifactDiligentTimelineRenderWindow *gpuCurveWindow_ = nullptr;
  QWidget *gpuCurveContainer_ = nullptr;
  bool gpuCurveSnapshotPending_ = false;
  quint64 gpuCurveSnapshotGeneration_ = 0;
  QWidget *curveEditorPage_ = nullptr;
  QWidget *curveToolbar_ = nullptr;
  QWidget *timelineLeftPanel_ = nullptr;
  QWidget *leftNavigatorSpacer_ = nullptr;
  QSplitter *mainSplitter_ = nullptr;
  QVBoxLayout *timelineLayout_ = nullptr;
  int timelineLeftWidth_ = 0;
  int curveLeftWidth_ = 0;
  QStackedWidget *timelineModeStack_ = nullptr;
  TimelineToolCallbackButton *timelineModeButton_ = nullptr;
  TimelineToolCallbackButton *curveModeButton_ = nullptr;
  QWidget *curvePropertyPanel_ = nullptr;
  QLabel *curvePropertySummaryLabel_ = nullptr;
  QListWidget *curvePropertyList_ = nullptr;
  int focusedCurveTrackIndex_ = -1;
  QSet<QString> selectedPropertyPaths_;
  bool curveFocusPinned_ = false;
  bool curveShowAllChannels_ = false;
  QLabel *curveEditorSummaryLabel_ = nullptr;
  QToolButton *curveEditorModeButton_ = nullptr;
  QToolButton *curveEditorFitButton_ = nullptr;
  QToolButton *curveEditorValueButton_ = nullptr;
  QToolButton *curveEditorFrameButton_ = nullptr;
  QLabel *curveKeyEditHint_ = nullptr;
  QToolButton *curveEditorHandleButton_ = nullptr;
  QToolButton *curveEditorAutoTangentButton_ = nullptr;
  QToolButton *curveEditorFlatTangentButton_ = nullptr;
  QToolButton *curveEditorLinearTangentButton_ = nullptr;
  QToolButton *curveEditorBrokenTangentButton_ = nullptr;
  QToolButton *curveEditorUnifiedTangentButton_ = nullptr;
  QToolButton *curveEditorConstantButton_ = nullptr;
  QToolButton *curveEditorBezierButton_ = nullptr;
  QToolButton *curveEditorPinButton_ = nullptr;
  bool curveHandleEditingEnabled_ = false;
  ArtifactTimelineScrubBar *scrubBar_ = nullptr;
  ArtifactTimeCodeWidget *timeCodeWidget_ = nullptr;
  WorkAreaControl *workArea_ = nullptr;
  QWidget *rightPanel_ = nullptr;
  ArtifactTimelineNavigatorWidget *navigator_ = nullptr;
  ArtifactTimelineGlobalSwitches *globalSwitches_ = nullptr;
  CompositionID compositionId_;
  QString selectedTimelineTransitionId_;
  bool shyActive_ = false;
  QString filterText_;
  QStringList recentLayerNames_;
  QString lastCurrentLayerName_;
  LayerID lastAutoScrolledLayerId_;
  QVector<LayerID> searchResultLayerIds_;
  int searchResultIndex_ = -1;
   QVector<TimelineRowDescriptor> trackRows_;
   bool modifiedPropertiesEmpty_ = false;
   std::vector<CurveTrack> curveTracks_;
   // updateCurvePropertyList() runs per seek; rebuild the QListWidget only
   // when the channel inventory actually changed.
   QString curvePropertyListSignature_;
  QVector<CurveTrackBinding> curveBindings_;
  QString curveEditorSignature_;
  CurveEditorGraphMode curveEditorGraphMode_ = CurveEditorGraphMode::Value;
  bool syncingLayerSelection_ = false;
  bool syncingVerticalOffset_ = false;
  bool syncingNavigatorViewport_ = false;
  double currentFrame_ = 0.0;
  bool curveEditorDragging_ = false;
  bool curveEditorUndoPending_ = false;
  QVector<KeyframePropertySnapshot> curveEditorUndoBeforeSnapshots_;
  QSet<QString> curveEditorUndoBeforeSelectionKeys_;
  ArtifactCore::EventBus::Subscription compositionChangedSubscription_;
  ArtifactCore::EventBus::Subscription markerChangedSubscription_;
  ArtifactCore::EventBus eventBus_ = ArtifactCore::globalEventBus();
  std::vector<ArtifactCore::EventBus::Subscription> eventBusSubscriptions_;
  // refreshTracks() の重複キューイング防止フラグ。
  // ProjectChangedEvent と LayerChangedEvent が同一フレームで両方発火した場合に
  // refreshTracks() が 2 回実行されるのを防ぐ。
  bool pendingRefresh_ = false;
  bool pendingCompositionRefresh_ = false;
  bool pendingKeyframeMoveRefresh_ = false;
  // selection sync の重複キューイング防止フラグ。
  // SelectionChangedEvent と LayerSelectionChangedEvent が同時に来ても
  // painter / labels 更新を 1 回にまとめる。
  bool pendingSelectionSync_ = false;
  bool pendingSelectionSyncForceRefresh_ = false;
  // RAM preview events can arrive for many frames in one playback interval.
  // Keep the expensive full cache-bar snapshot off the playhead hot path.
  std::atomic_bool cacheVisualRefreshPending_ = false;
  QTimer* curveEditorRefreshTimer_ = nullptr;
  QTimer* playbackVisualTimer_ = nullptr;
  QTimer* audioPreviewStopTimer_ = nullptr;
  QElapsedTimer playbackVisualClock_;
  int audioPreviewFrame_ = 0;
  qint64 lastInteractiveSeekFrame_ = std::numeric_limits<qint64>::min();
  double playbackVisualBaseFrame_ = 0.0;
  double playbackVisualPresentedFrame_ = 0.0;
  double playbackVisualRateFps_ = 1.0;
  double playbackVisualSpeed_ = 1.0;
  bool graphEditorVisible_ = false;
  bool graphEditorNeedsFit_ = false;
  bool audioPreviewActive_ = false;
  // JKL シャトル state
  QElapsedTimer shuttleLastKeyTime_;
  int shuttleLastKey_ = 0;
  bool shuttleKArmed_ = false;
  QElapsedTimer shuttleKTime_;
  QString audioWaveformSummary_;
  QHash<QString, CachedAudioWaveform> audioWaveformCache_;
  QSet<QString> pendingAudioWaveformBuilds_;
  QHash<QString, QVector<QImage>> sourceThumbnailCache_;
  QFuture<QVector<QImage>> sourceThumbnailFuture_;
  QString sourceThumbnailActiveKey_;
  bool sourceThumbnailPollQueued_ = false;
  QHash<QString, QJsonArray> keyframeSnippets_;
};

CurveEditorGraphMode curveEditorGraphModeFromSettings()
{
  if (const auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
    return settings->timelineGraphEditorModeText().compare(
               QStringLiteral("Speed"), Qt::CaseInsensitive) == 0
               ? CurveEditorGraphMode::Speed
               : CurveEditorGraphMode::Value;
  }
  return CurveEditorGraphMode::Value;
}

void persistCurveEditorGraphMode(CurveEditorGraphMode mode)
{
  if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
    settings->setTimelineGraphEditorModeText(
        mode == CurveEditorGraphMode::Speed ? QStringLiteral("Speed")
                                            : QStringLiteral("Value"));
  }
}

ArtifactTimelineWidget::Impl::Impl() {
  QSettings settings;
  settings.beginGroup(QStringLiteral("Timeline/KeyframeSnippets"));
  const QStringList names = settings.childKeys();
  for (const auto &name : names) {
    const auto document = QJsonDocument::fromJson(
        settings.value(name).toByteArray());
    if (document.isArray() && !document.array().isEmpty()) {
      keyframeSnippets_.insert(name, document.array());
    }
  }
  settings.endGroup();
}

ArtifactTimelineWidget::Impl::~Impl() {
  QSettings settings;
  settings.beginGroup(QStringLiteral("Timeline/KeyframeSnippets"));
  settings.remove(QString());
  for (auto it = keyframeSnippets_.cbegin(); it != keyframeSnippets_.cend(); ++it) {
    settings.setValue(it.key(),
                      QJsonDocument(it.value()).toJson(QJsonDocument::Compact));
  }
  settings.endGroup();
}

void ArtifactTimelineWidget::updateCacheVisuals()
{
  if (!impl_ || !impl_->scrubBar_) {
    return;
  }

  if (auto* svc = ArtifactPlaybackService::instance()) {
    const auto visuals = buildTimelineCacheVisuals(svc);
    impl_->scrubBar_->setFrameStateBitmaps(visuals.readyFrames,
                                           visuals.failedFrames,
                                           visuals.onDiskFrames);
    impl_->scrubBar_->setCachedFrameRange(
        static_cast<int>(svc->ramPreviewRange().start()),
        static_cast<int>(svc->ramPreviewRange().end()),
        svc->isRamPreviewEnabled());
    const auto summary = svc->ramPreviewSummary();
    QString cacheToolTip =
        QStringLiteral("RAM Preview\n%1 of %2 frames playable · %3% ready")
            .arg(summary.playableFrames)
            .arg(summary.rangeFrames)
            .arg(QString::number(summary.buildRangeProgress * 100.0f, 'f', 0));
    if (summary.buildQueuePendingFrames > 0) {
      cacheToolTip += QStringLiteral("\n%1 frames building")
                          .arg(summary.buildQueuePendingFrames);
    }
    if (summary.failedFrames > 0) {
      cacheToolTip += QStringLiteral("\n%1 frames failed")
                          .arg(summary.failedFrames);
    }
    impl_->scrubBar_->setToolTip(cacheToolTip);
  }
}

void ArtifactTimelineWidget::refreshCurveEditorTracks()
{
  if (!impl_ || !impl_->curveEditor_ || impl_->curveEditorDragging_) {
    return;
  }

  const bool speedGraph =
      impl_->curveEditorGraphMode_ == CurveEditorGraphMode::Speed;
  // CE-14: the Speed graph is editable by key moves only. The widget's derived
  // mode rejects inserts/deletes/copy/paste/clones and tangent edits, which
  // would otherwise write derived numbers into the source property.
  impl_->curveEditor_->setDerivedGraphMode(speedGraph);
  impl_->curveEditor_->setKeyEditingEnabled(true);
  impl_->curveEditor_->setHandleEditingEnabled(!speedGraph &&
                                               impl_->curveHandleEditingEnabled_);

  ArtifactCompositionPtr composition;
  if (auto* svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }

  ArtifactLayerSelectionManager* selectionManager = nullptr;
  if (auto* app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }

  const auto channelFilter = impl_->painterTrackView_
                                  ? impl_->painterTrackView_->propertyChannelFilter()
                                  : ArtifactTimelineTrackPainterView::PropertyChannelFilter::All;
  const auto payload = (impl_->curveEditorGraphMode_ == CurveEditorGraphMode::Speed)
                           ? collectCurveEditorSpeedPayload(composition, selectionManager, channelFilter,
                                                            impl_->selectedPropertyPaths_)
                           : collectCurveEditorPayload(composition, selectionManager, channelFilter,
                                                       impl_->selectedPropertyPaths_);
  const QString modeTag = (impl_->curveEditorGraphMode_ == CurveEditorGraphMode::Speed)
                              ? QStringLiteral("speed")
                              : QStringLiteral("value");
  const QString combinedSignature =
      payload.signature + QLatin1Char('|') + modeTag;
  const bool signatureChanged = combinedSignature != impl_->curveEditorSignature_;
  if (signatureChanged) {
    impl_->curveEditorSignature_ = combinedSignature;
    impl_->curveTracks_ = payload.tracks;
    impl_->curveBindings_ = payload.bindings;
    qDebug() << "[CurveEditor] refresh"
             << "mode=" << modeTag
             << "tracks=" << payload.tracks.size()
             << "bindings=" << payload.bindings.size()
             << "summary=" << payload.summary;
    impl_->curveEditor_->setTracks(payload.tracks);
  }

  const auto markers = impl_->painterTrackView_
                           ? impl_->painterTrackView_->selectedKeyframeMarkers()
                           : QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>();
  const int selectionFocusTrack =
      curveTrackIndexForSelection(impl_->curveBindings_, markers);
  if (impl_->curveShowAllChannels_) {
    impl_->focusedCurveTrackIndex_ = -1;
    impl_->curveFocusPinned_ = false;
  } else if (selectionFocusTrack >= 0) {
    impl_->focusedCurveTrackIndex_ = selectionFocusTrack;
    impl_->curveFocusPinned_ = true;
  } else if (!markers.isEmpty()) {
    impl_->focusedCurveTrackIndex_ = -1;
    impl_->curveFocusPinned_ = false;
  } else if (impl_->graphEditorNeedsFit_ && !impl_->curveTracks_.empty()) {
    const QString currentPropertyPath =
        impl_->layerTimelinePanel_
            ? impl_->layerTimelinePanel_->currentPropertyPath().trimmed()
            : QString();
    int preferredTrack = -1;
    if (!currentPropertyPath.isEmpty()) {
      for (int i = 0; i < impl_->curveBindings_.size(); ++i) {
        if (impl_->curveBindings_[i].propertyPath == currentPropertyPath) {
          preferredTrack = i;
          break;
        }
      }
    }
    impl_->focusedCurveTrackIndex_ = preferredTrack >= 0 ? preferredTrack : 0;
    impl_->curveFocusPinned_ = true;
  } else if (!impl_->curveFocusPinned_) {
    impl_->focusedCurveTrackIndex_ = -1;
  }

  if (impl_->curveEditorSummaryLabel_) {
    const QString detailSummary =
        signatureChanged ? payload.summary
                         : curveEditorSummaryForTracks(impl_->curveTracks_);
    const auto selectedMarkers =
        impl_->painterTrackView_ ? impl_->painterTrackView_->selectedKeyframeMarkers()
                                 : QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>();
    const bool singleKey = selectedMarkers.size() == 1;
    if (impl_->curveEditorFrameButton_) {
      impl_->curveEditorFrameButton_->setText(singleKey
          ? QStringLiteral("Frame  %1...").arg(selectedMarkers.front().frame, 0, 'f', 0)
          : QStringLiteral("Frame..."));
    }
    if (impl_->curveEditorValueButton_) {
      impl_->curveEditorValueButton_->setText(singleKey
          ? QStringLiteral("Value  %1...").arg(selectedMarkers.front().value.toDouble(), 0, 'g', 6)
          : QStringLiteral("Value..."));
    }
    if (impl_->curveKeyEditHint_) {
      impl_->curveKeyEditHint_->setVisible(selectedMarkers.isEmpty());
    }
    impl_->curveEditorSummaryLabel_->setText(
        impl_->curveEditorGraphMode_ == CurveEditorGraphMode::Speed
            ? QStringLiteral("Speed Graph")
            : QStringLiteral("Value Graph"));
    impl_->curveEditorSummaryLabel_->setToolTip(
        QStringLiteral("%1\n%2")
            .arg(detailSummary,
                 selectedMarkers.isEmpty()
                     ? QStringLiteral("No keyframes selected")
                     : formatSelectedKeyframeSummary(
                           selectedMarkers,
                           static_cast<qint64>(std::llround(
                               std::max(0.0, impl_->currentFrame_))))));
  }

  if (impl_->curveEditorModeButton_) {
    const QSignalBlocker blocker(impl_->curveEditorModeButton_);
    impl_->curveEditorModeButton_->setText(
        impl_->curveEditorGraphMode_ == CurveEditorGraphMode::Speed
            ? QStringLiteral("Speed Graph")
            : QStringLiteral("Value Graph"));
    impl_->curveEditorModeButton_->setToolTip(
        impl_->curveEditorGraphMode_ == CurveEditorGraphMode::Speed
            ? QStringLiteral("Speed graph mode (click to switch to Value)")
            : QStringLiteral("Value graph mode (click to switch to Speed)"));
  }

  impl_->curveEditor_->setCurrentFrame(
      static_cast<int64_t>(std::llround(std::max(0.0, impl_->currentFrame_))));
  impl_->curveEditor_->setHandleEditingEnabled(!speedGraph &&
                                               impl_->curveHandleEditingEnabled_);
  if (impl_->graphEditorVisible_ && impl_->curveEditor_) {
    impl_->curveEditor_->focusTrack(impl_->focusedCurveTrackIndex_);
  }
  if (impl_->graphEditorVisible_ && impl_->graphEditorNeedsFit_) {
    // focusTrack already fits the selected channel (or all channels).
    impl_->graphEditorNeedsFit_ = false;
  }
  if (impl_->curveEditorHandleButton_) {
    const QSignalBlocker blocker(impl_->curveEditorHandleButton_);
    impl_->curveEditorHandleButton_->setEnabled(!speedGraph);
    impl_->curveEditorHandleButton_->setChecked(!speedGraph &&
                                                impl_->curveHandleEditingEnabled_);
    impl_->curveEditorHandleButton_->setText(
        speedGraph
            ? QStringLiteral("Handles N/A")
            : (impl_->curveHandleEditingEnabled_ ? QStringLiteral("Handles On")
                                                 : QStringLiteral("Handles Off")));
    impl_->curveEditorHandleButton_->setToolTip(
        speedGraph
            ? QStringLiteral("Speed graph uses the averaged segment slope; "
                             "handles are derived, not editable")
            : impl_->curveHandleEditingEnabled_
            ? QStringLiteral("Bezier handle editing is enabled")
            : QStringLiteral("Bezier handle editing is disabled for safer graph edits"));
  }
  if (impl_->curveEditorValueButton_) {
    const bool hasSelection =
        impl_->painterTrackView_ && impl_->painterTrackView_->hasNumericSelectedKeyframes();
    impl_->curveEditorValueButton_->setEnabled(!speedGraph && hasSelection);
    impl_->curveEditorValueButton_->setToolTip(
        speedGraph
            ? QStringLiteral("Speed graph keys are edited by dragging; the value is derived")
            : (hasSelection
                   ? QStringLiteral("Set the numeric value of selected keyframes")
                   : QStringLiteral("Select one or more keyframes to set their value")));
    impl_->curveEditorValueButton_->setVisible(true);
  }
  if (impl_->curveEditorFrameButton_) {
    const bool hasSelection =
        impl_->painterTrackView_ && impl_->painterTrackView_->hasNumericSelectedKeyframes();
    impl_->curveEditorFrameButton_->setEnabled(hasSelection);
    impl_->curveEditorFrameButton_->setToolTip(
        speedGraph
            ? QStringLiteral("Retime the selected keyframes; the current speed is preserved")
            : QStringLiteral("Set the frame of selected keyframes"));
    impl_->curveEditorFrameButton_->setVisible(true);
  }
  for (auto *button : {impl_->curveEditorAutoTangentButton_,
                       impl_->curveEditorFlatTangentButton_,
                       impl_->curveEditorLinearTangentButton_,
                       impl_->curveEditorBrokenTangentButton_,
                       impl_->curveEditorUnifiedTangentButton_,
                       impl_->curveEditorConstantButton_,
                       impl_->curveEditorBezierButton_}) {
    if (button) {
      button->setEnabled(!speedGraph);
    }
  }
  if (impl_->curveEditorPinButton_) {
    const QSignalBlocker blocker(impl_->curveEditorPinButton_);
    impl_->curveEditorPinButton_->setChecked(impl_->curveFocusPinned_);
    impl_->curveEditorPinButton_->setText(
        impl_->curveFocusPinned_ ? QStringLiteral("Selected Channel")
                                 : QStringLiteral("All Channels"));
    impl_->curveEditorPinButton_->setToolTip(
        impl_->curveFocusPinned_
            ? QStringLiteral("Show only the selected or current channel")
            : QStringLiteral("Show every visible curve channel"));
    QPalette pal = impl_->curveEditorPinButton_->palette();
    pal.setColor(QPalette::ButtonText,
                 impl_->curveFocusPinned_ ? QColor(255, 240, 170)
                                          : QColor(200, 220, 255));
    pal.setColor(QPalette::Button,
                 impl_->curveFocusPinned_ ? QColor(92, 70, 18)
                                          : QColor(36, 44, 58));
    impl_->curveEditorPinButton_->setPalette(pal);
    impl_->curveEditorPinButton_->setAutoFillBackground(true);
  }
  updateCurvePropertyList();
  if (impl_->graphEditorVisible_) {
    syncGpuCurveSnapshot();
  }
}

void ArtifactTimelineWidget::showValueGraph()
{
  if (!impl_) {
    return;
  }
  impl_->curveEditorGraphMode_ = CurveEditorGraphMode::Value;
  persistCurveEditorGraphMode(impl_->curveEditorGraphMode_);
  impl_->graphEditorNeedsFit_ = true;
  toggleGraphEditorMode(true, Qt::ShortcutFocusReason);
  refreshCurveEditorTracks();
}

void ArtifactTimelineWidget::showSpeedGraph()
{
  if (!impl_) {
    return;
  }
  impl_->curveEditorGraphMode_ = CurveEditorGraphMode::Speed;
  persistCurveEditorGraphMode(impl_->curveEditorGraphMode_);
  impl_->graphEditorNeedsFit_ = true;
  toggleGraphEditorMode(true, Qt::ShortcutFocusReason);
  refreshCurveEditorTracks();
}

void ArtifactTimelineWidget::showKeyPatternDialog()
{
  if (!impl_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition || !impl_->layerTimelinePanel_) {
    return;
  }

  ArtifactLayerSelectionManager *selectionManager = nullptr;
  if (auto *app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }

  const auto selectedLayers = selectedTimelineLayers(selectionManager);
  const auto selectedMarkers =
      impl_->painterTrackView_ ? impl_->painterTrackView_->selectedKeyframeMarkers()
                               : QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>();
  const QString propertyPath = selectedPropertyPathForKeyPattern(
      impl_->layerTimelinePanel_, impl_->painterTrackView_->keyframeMarkersView(),
      selectedMarkers);
  const auto targets = collectKeyPatternTargets(selectedLayers, propertyPath);
  if (targets.isEmpty()) {
    timelineDebugMessage(QStringLiteral("Key Pattern Dialog needs a selected property and at least one layer."));
    return;
  }

  const double compositionBpmFps = safeTimelineFrameRate(
      static_cast<double>(composition->frameRate().framerate()), 60.0);
  ArtifactCore::KeyframePatternRequest request;
  request.preset = ArtifactCore::KeyframePatternPreset::Ramp;
  request.startFrame = std::max(0.0, impl_->currentFrame_);
  request.endFrame = request.startFrame + 24.0;
  request.cycles = 1.0;
  request.amplitude = 60.0;
  request.phase = 0.0;
  request.delayFrames = 2.0;
  request.bpm = compositionBpmFps * 2.0;
  request.damping = 4.0;
  request.settleOscillation = 3.0;
  request.stepCount = 6;
  request.sampleCount = 12;
  request.seed = 1;
  request.frameScale = static_cast<int>(timelineFrameRateScale(composition));

  if (const auto firstLayer = targets.front().layer) {
    if (const auto property = firstLayer->getProperty(propertyPath)) {
      request.baseValue = property->getValue();
      bool ok = false;
      const double baseNumeric = request.baseValue.toDouble(&ok);
      if (ok) {
        request.targetValue = baseNumeric + request.amplitude;
      } else {
        request.targetValue = request.baseValue;
      }
    }
  }

  auto *dialog = new KeyPatternDialog(
      this,
      [this, composition, targets](const ArtifactCore::KeyframePatternRequest &request) {
        QString message;
        QPointer<ArtifactTimelineWidget> self(this);
        if (applyKeyPatternToTargets(
                composition, targets, request, &message,
                [self]() {
                  if (!self) {
                    return;
                  }
                  self->refreshTracks();
                  self->updateKeyframeState();
                  self->updateSelectionState();
                })) {
          if (!message.isEmpty()) {
            timelineDebugMessage(message);
          }
        } else if (!message.isEmpty()) {
          timelineDebugMessage(message);
        }
      },
      request);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->show();
}

void ArtifactTimelineWidget::applyAnimationPreset(
    const ArtifactCore::KeyframePatternPreset preset)
{
  if (!impl_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition || !impl_->layerTimelinePanel_) {
    return;
  }

  ArtifactLayerSelectionManager *selectionManager = nullptr;
  if (auto *app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }

  const auto selectedLayers = selectedTimelineLayers(selectionManager);
  const auto selectedMarkers =
      impl_->painterTrackView_ ? impl_->painterTrackView_->selectedKeyframeMarkers()
                               : QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>();
  const QString propertyPath = selectedPropertyPathForKeyPattern(
      impl_->layerTimelinePanel_, impl_->painterTrackView_->keyframeMarkersView(),
      selectedMarkers);
  const auto targets = collectKeyPatternTargets(selectedLayers, propertyPath);
  if (targets.isEmpty()) {
    timelineDebugMessage(
        QStringLiteral("Animation preset needs a selected property and at least one layer."));
    return;
  }

  const double compositionBpmFps = safeTimelineFrameRate(
      static_cast<double>(composition->frameRate().framerate()), 60.0);
  ArtifactCore::KeyframePatternRequest request;
  request.preset = preset;
  request.startFrame = std::max(0.0, impl_->currentFrame_);
  request.endFrame = request.startFrame + 24.0;
  request.cycles = 1.0;
  request.amplitude = 60.0;
  request.phase = 0.0;
  request.delayFrames = 2.0;
  request.bpm = compositionBpmFps * 2.0;
  request.damping = 4.0;
  request.settleOscillation = 3.0;
  request.stepCount = 6;
  request.sampleCount = 12;
  request.seed = 1;
  request.frameScale = static_cast<int>(timelineFrameRateScale(composition));

  switch (preset) {
  case ArtifactCore::KeyframePatternPreset::Stagger:
    request.delayFrames = 2.0;
    break;
  case ArtifactCore::KeyframePatternPreset::Pulse:
    request.endFrame = request.startFrame + 12.0;
    request.amplitude = 40.0;
    break;
  case ArtifactCore::KeyframePatternPreset::Bounce:
    request.sampleCount = 8;
    request.amplitude = 48.0;
    break;
  case ArtifactCore::KeyframePatternPreset::Shake:
    request.sampleCount = 10;
    request.amplitude = 14.0;
    break;
  case ArtifactCore::KeyframePatternPreset::Loop:
  case ArtifactCore::KeyframePatternPreset::Wave:
    request.cycles = 2.0;
    request.sampleCount = 18;
    request.amplitude = 32.0;
    break;
  case ArtifactCore::KeyframePatternPreset::Step:
    request.stepCount = 6;
    request.endFrame = request.startFrame + 18.0;
    request.amplitude = 0.0;
    break;
  case ArtifactCore::KeyframePatternPreset::RandomHold:
    request.sampleCount = 10;
    request.amplitude = 20.0;
    request.seed = static_cast<quint32>(std::max(1.0, std::round(impl_->currentFrame_)));
    break;
  case ArtifactCore::KeyframePatternPreset::Overshoot:
    request.amplitude = 24.0;
    request.endFrame = request.startFrame + 14.0;
    break;
  case ArtifactCore::KeyframePatternPreset::Settle:
    request.amplitude = 18.0;
    request.damping = 5.0;
    request.settleOscillation = 3.0;
    request.endFrame = request.startFrame + 18.0;
    break;
  case ArtifactCore::KeyframePatternPreset::BeatSync:
    request.sampleCount = 8;
    request.bpm = compositionBpmFps * 2.0;
    request.endFrame = request.startFrame + 24.0;
    break;
  case ArtifactCore::KeyframePatternPreset::Ramp:
  default:
    break;
  }

  if (const auto firstLayer = targets.front().layer) {
    if (const auto property = firstLayer->getProperty(propertyPath)) {
      request.baseValue = property->getValue();
      bool ok = false;
      const double baseNumeric = request.baseValue.toDouble(&ok);
      if (ok) {
        switch (preset) {
        case ArtifactCore::KeyframePatternPreset::Pulse:
          request.targetValue = baseNumeric + std::max(1.0, request.amplitude);
          break;
        case ArtifactCore::KeyframePatternPreset::Shake:
        case ArtifactCore::KeyframePatternPreset::RandomHold:
          request.targetValue = request.baseValue;
          break;
        case ArtifactCore::KeyframePatternPreset::Settle:
          request.targetValue = baseNumeric + request.amplitude;
          break;
        default:
          request.targetValue = baseNumeric + request.amplitude;
          break;
        }
      } else {
        request.targetValue = request.baseValue;
      }
    }
  }

  QString message;
  QPointer<ArtifactTimelineWidget> self(this);
  if (applyKeyPatternToTargets(
          composition, targets, request, &message,
          [self]() {
            if (!self) {
              return;
            }
            self->refreshTracks();
            self->updateKeyframeState();
            self->updateSelectionState();
          })) {
    if (!message.isEmpty()) {
      timelineDebugMessage(message);
    }
  } else if (!message.isEmpty()) {
    timelineDebugMessage(message);
  }
}

void ArtifactTimelineWidget::applyQuickMotion(QuickMotionRecipe recipe)
{
  if (!impl_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition || !impl_->layerTimelinePanel_) {
    return;
  }

  ArtifactLayerSelectionManager *selectionManager = nullptr;
  if (auto *app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }

  const auto selectedLayers = selectedTimelineLayers(selectionManager);
  const auto selectedMarkers =
      impl_->painterTrackView_ ? impl_->painterTrackView_->selectedKeyframeMarkers()
                               : QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>();
  QString propertyPath = selectedPropertyPathForKeyPattern(
      impl_->layerTimelinePanel_, impl_->painterTrackView_->keyframeMarkersView(),
      selectedMarkers);
  // Unlike applyAnimationPreset(), a recipe still works when no timeline
  // property is focused. Position is the most common motion target.
  if (propertyPath.isEmpty()) {
    propertyPath = QStringLiteral("transform.position.x");
  }

  const auto targets = collectKeyPatternTargets(selectedLayers, propertyPath);
  if (targets.isEmpty()) {
    timelineDebugMessage(
        QStringLiteral("Quick Motion needs at least one selected layer."));
    return;
  }

  const double compositionFps = safeTimelineFrameRate(
      static_cast<double>(composition->frameRate().framerate()), 60.0);
  ArtifactCore::KeyframePatternRequest request;
  request.startFrame = std::max(0.0, impl_->currentFrame_);
  request.phase = 0.0;
  request.frameScale = static_cast<int>(timelineFrameRateScale(composition));
  request.seed = static_cast<quint32>(
      std::max(1.0, std::round(impl_->currentFrame_)));
  request.bpm = compositionFps * 2.0;

  switch (recipe) {
  case QuickMotionRecipe::PopIn:
    request.preset = ArtifactCore::KeyframePatternPreset::Overshoot;
    request.endFrame = request.startFrame + 14.0;
    request.amplitude = 48.0;
    request.sampleCount = 8;
    break;
  case QuickMotionRecipe::SnapBack:
    request.preset = ArtifactCore::KeyframePatternPreset::Settle;
    request.endFrame = request.startFrame + 18.0;
    request.amplitude = 32.0;
    request.damping = 6.0;
    request.settleOscillation = 2.0;
    request.sampleCount = 10;
    break;
  case QuickMotionRecipe::StaggerWave:
  default:
    request.preset = ArtifactCore::KeyframePatternPreset::Stagger;
    request.endFrame = request.startFrame + 24.0;
    request.amplitude = 72.0;
    request.delayFrames = 4.0;
    break;
  }

  if (const auto firstLayer = targets.front().layer) {
    if (const auto property = firstLayer->getProperty(propertyPath)) {
      request.baseValue = property->getValue();
      bool ok = false;
      const double baseNumeric = request.baseValue.toDouble(&ok);
      if (ok) {
        request.targetValue = QVariant(baseNumeric + std::max(1.0, request.amplitude));
      } else {
        request.targetValue = request.baseValue;
      }
    }
  }

  QString message;
  QPointer<ArtifactTimelineWidget> self(this);
  if (applyKeyPatternToTargets(
          composition, targets, request, &message,
          [self]() {
            if (!self) {
              return;
            }
            self->refreshTracks();
            self->updateKeyframeState();
            self->updateSelectionState();
          })) {
    if (!message.isEmpty()) {
      timelineDebugMessage(message);
    }
  } else if (!message.isEmpty()) {
    timelineDebugMessage(message);
  }
}

void ArtifactTimelineWidget::applyKeyPattern(
    const ArtifactCore::KeyframePatternRequest &request)
{
  if (!impl_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition || !impl_->layerTimelinePanel_) {
    return;
  }

  ArtifactLayerSelectionManager *selectionManager = nullptr;
  if (auto *app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }

  const auto selectedLayers = selectedTimelineLayers(selectionManager);
  const auto selectedMarkers =
      impl_->painterTrackView_ ? impl_->painterTrackView_->selectedKeyframeMarkers()
                               : QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>();
  const QString propertyPath = selectedPropertyPathForKeyPattern(
      impl_->layerTimelinePanel_, impl_->painterTrackView_->keyframeMarkersView(),
      selectedMarkers);
  const auto targets = collectKeyPatternTargets(selectedLayers, propertyPath);
  QString message;
  QPointer<ArtifactTimelineWidget> self(this);
  if (applyKeyPatternToTargets(
          composition, targets, request, &message,
          [self]() {
            if (!self) {
              return;
            }
            self->refreshTracks();
            self->updateKeyframeState();
            self->updateSelectionState();
          })) {
    timelineDebugMessage(message);
  } else if (!message.isEmpty()) {
    timelineDebugMessage(message);
  }
}

bool ArtifactTimelineWidget::applyTrajectoryToProperty(
    const LayerID& layerId, const QString& propertyPath,
    const QVector<QPointF>& trajectory, const int startFrame,
    const int numFrames)
{
  if (trajectory.isEmpty() || numFrames <= 0 || !impl_) return false;

  ArtifactCompositionPtr composition;
  if (auto* service = ArtifactProjectService::instance()) {
    composition = service->currentComposition().lock();
  }
  if (!composition) return false;

  const auto layer = composition->layerById(layerId);
  if (!layer) return false;
  const auto property = layer->getProperty(propertyPath);
  if (!property) return false;

  const double frameRate = composition->frameRate().framerate();
  if (!std::isfinite(frameRate) || frameRate <= 0.0 || frameRate > 10000.0) {
    return false;
  }
  const int frameScale = std::max(1, static_cast<int>(std::llround(frameRate)));

  const QVector<ArtifactCore::TrajectoryKeyframe> generated =
      ArtifactCore::KeyframePatternGenerator::generateFromTrajectory(
          trajectory, startFrame, numFrames, frameScale);
  if (generated.isEmpty()) return false;

  const QVector<KeyframePropertyRef> refs{{layerId, propertyPath}};
  const auto before = captureKeyframePropertySnapshots(composition, refs);
  property->setAnimatable(true);
  property->clearKeyFrames();
  for (const auto& keyframe : generated) {
    property->addKeyFrame(
        keyframe.time, QVariant::fromValue(keyframe.value),
        static_cast<ArtifactCore::InterpolationType>(0));
  }
  layer->setDirty();
  layer->changed();

  bool undoAccepted = true;
  if (auto* manager = UndoManager::instance()) {
    const auto after = captureKeyframePropertySnapshots(composition, refs);
    QPointer<ArtifactTimelineWidget> self(this);
    undoAccepted = manager->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
        QStringLiteral("Apply Motion Trajectory"),
        TimelineKeyframeSnapshotCommand::Operation{
        [composition, after, self]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, after);
          if (self) {
            self->refreshTracks();
            self->updateKeyframeState();
            self->updateSelectionState();
          }
          return applied;
        }},
        TimelineKeyframeSnapshotCommand::Operation{
        [composition, before, self]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, before);
          if (self) {
            self->refreshTracks();
            self->updateKeyframeState();
            self->updateSelectionState();
          }
          return applied;
        }}));
    if (!undoAccepted) {
      applyKeyframePropertySnapshots(composition, before);
    }
  }
  refreshTracks();
  updateKeyframeState();
  updateSelectionState();
  return undoAccepted;
}

bool ArtifactTimelineWidget::isGraphEditorFocusWidget(const QWidget *widget) const
{
  if (!impl_ || !widget) {
    return false;
  }

  const QWidget *cursor = widget;
  while (cursor) {
    if (cursor == impl_->curveEditor_ || cursor == impl_->gpuCurveContainer_ ||
        cursor == impl_->curveEditorPage_ ||
        cursor == impl_->curvePropertyList_ ||
        cursor == impl_->curveEditorModeButton_ ||
        cursor == impl_->curveEditorFitButton_ ||
        cursor == impl_->curveEditorValueButton_ ||
        cursor == impl_->curveEditorFrameButton_ ||
        cursor == impl_->curveEditorHandleButton_ ||
        cursor == impl_->curveEditorAutoTangentButton_ ||
        cursor == impl_->curveEditorFlatTangentButton_ ||
        cursor == impl_->curveEditorLinearTangentButton_ ||
        cursor == impl_->curveEditorPinButton_) {
      return true;
    }
    cursor = cursor->parentWidget();
  }
  return false;
}

void ArtifactTimelineWidget::advanceGraphEditorFocus(const bool reverse)
{
  if (!impl_ || !impl_->graphEditorVisible_) {
    return;
  }

  QVector<QWidget *> focusOrder;
  if (impl_->curvePropertyList_) {
    focusOrder.push_back(impl_->curvePropertyList_);
  }
  if (impl_->gpuCurveContainer_ && impl_->gpuCurveWindow_ &&
      impl_->gpuCurveWindow_->isGpuReady()) {
    focusOrder.push_back(impl_->gpuCurveContainer_);
  } else if (impl_->curveEditor_) {
    focusOrder.push_back(impl_->curveEditor_);
  }
  if (impl_->curveEditorFitButton_) {
    focusOrder.push_back(impl_->curveEditorFitButton_);
  }
  if (impl_->curveEditorHandleButton_) {
    focusOrder.push_back(impl_->curveEditorHandleButton_);
  }
  if (impl_->curveEditorFrameButton_ &&
      impl_->curveEditorFrameButton_->isVisible()) {
    focusOrder.push_back(impl_->curveEditorFrameButton_);
  }
  if (impl_->curveEditorValueButton_ &&
      impl_->curveEditorValueButton_->isVisible()) {
    focusOrder.push_back(impl_->curveEditorValueButton_);
  }
  if (impl_->curveEditorAutoTangentButton_) {
    focusOrder.push_back(impl_->curveEditorAutoTangentButton_);
  }
  if (impl_->curveEditorFlatTangentButton_) {
    focusOrder.push_back(impl_->curveEditorFlatTangentButton_);
  }
  if (impl_->curveEditorLinearTangentButton_) {
    focusOrder.push_back(impl_->curveEditorLinearTangentButton_);
  }
  if (impl_->curveEditorPinButton_) {
    focusOrder.push_back(impl_->curveEditorPinButton_);
  }
  if (focusOrder.isEmpty()) {
    return;
  }

  QWidget *currentFocus = QApplication::focusWidget();
  int currentIndex = -1;
  for (int i = 0; i < focusOrder.size(); ++i) {
    if (focusOrder[i] == currentFocus ||
        (currentFocus && focusOrder[i]->isAncestorOf(currentFocus))) {
      currentIndex = i;
      break;
    }
  }

  const int nextIndex =
      currentIndex < 0
          ? (reverse ? focusOrder.size() - 1 : 0)
          : (currentIndex + (reverse ? focusOrder.size() - 1 : 1)) %
                focusOrder.size();
  if (auto *target = focusOrder[nextIndex]) {
    target->setFocus(Qt::TabFocusReason);
  }
}

void ArtifactTimelineWidget::toggleGraphEditorMode(const bool active,
                                                   const Qt::FocusReason reason)
{
  if (!impl_ || !impl_->globalSwitches_) {
    return;
  }

  impl_->globalSwitches_->setGraphEditorActive(active);
  if (!impl_->graphEditorVisible_) {
    if (impl_->painterTrackView_) {
      impl_->painterTrackView_->setFocus(reason);
    }
    return;
  }

  if (impl_->gpuCurveContainer_ && impl_->gpuCurveWindow_ &&
      impl_->gpuCurveWindow_->isGpuReady()) {
    impl_->gpuCurveContainer_->setFocus(reason);
  } else if (impl_->curveEditor_) {
    impl_->curveEditor_->setFocus(reason);
  } else if (impl_->curvePropertyList_) {
    impl_->curvePropertyList_->setFocus(reason);
  }
}

void ArtifactTimelineWidget::updateCurvePropertyList()
{
   if (!impl_ || !impl_->curvePropertyList_ || !impl_->curvePropertySummaryLabel_) {
    return;
   }

   QString signature = QString::number(impl_->focusedCurveTrackIndex_) + QChar('|');
   for (const auto &track : impl_->curveTracks_) {
     signature += track.name;
     signature += QChar('|');
     signature += QString::number(static_cast<qulonglong>(track.keys.size()));
     signature += QChar('|');
     signature += QString::number(static_cast<uint>(track.color.rgb()));
     signature += QChar(';');
   }
   if (signature == impl_->curvePropertyListSignature_) {
     return;
   }
   impl_->curvePropertyListSignature_ = signature;

   const QSignalBlocker blocker(impl_->curvePropertyList_);
  impl_->curvePropertyList_->clear();
  int propertyCount = 0;
  for (int i = 0; i < static_cast<int>(impl_->curveTracks_.size()); ++i) {
    const auto &track = impl_->curveTracks_[i];
    QString label = track.name;
    if (!track.keys.empty()) {
      const int keyCount = static_cast<int>(track.keys.size());
      label += QStringLiteral(" (%1 key%2)")
                   .arg(keyCount)
                   .arg(keyCount == 1 ? QString() : QStringLiteral("s"));
    }
    auto *item = new QListWidgetItem(label);
    item->setData(Qt::UserRole, i);
    item->setData(Qt::UserRole + 1, track.name);
    item->setToolTip(track.name);
    item->setSizeHint(QSize(0, Accessibility::scaledSize(46)));
    item->setTextAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    item->setForeground(track.color);
    impl_->curvePropertyList_->addItem(item);
    // Keep the channel inventory visible even while the graph is focused on
    // one curve.  Hiding the remaining tracks produced the large empty left
    // pane seen in the curve editor and removed the user's route back to a
    // sibling channel.
    const bool visible = impl_->focusedCurveTrackIndex_ < 0 ||
                         impl_->focusedCurveTrackIndex_ == i;
    item->setHidden(false);
    if (!visible) {
      item->setForeground(track.color.darker(145));
    }
    ++propertyCount;
  }
  if (propertyCount == 0) {
    auto* empty = new QListWidgetItem(QStringLiteral("Select an animated layer to show channels"));
    empty->setFlags(Qt::NoItemFlags);
    empty->setSizeHint(QSize(0, Accessibility::scaledSize(56)));
    impl_->curvePropertyList_->addItem(empty);
    impl_->curvePropertySummaryLabel_->setText(QStringLiteral("Animated Channels"));
    return;
  }

  if (impl_->focusedCurveTrackIndex_ >= propertyCount) {
    impl_->focusedCurveTrackIndex_ = -1;
    impl_->curveFocusPinned_ = false;
  }
  if (impl_->focusedCurveTrackIndex_ >= 0) {
    if (auto *item = impl_->curvePropertyList_->item(impl_->focusedCurveTrackIndex_)) {
      item->setSelected(true);
      impl_->curvePropertyList_->setCurrentItem(item);
    }
  } else {
    impl_->curvePropertyList_->setCurrentRow(-1);
  }
  impl_->curvePropertySummaryLabel_->setText(
      QStringLiteral("Animated Channels (%1)").arg(propertyCount));
}

ArtifactTimelineWidget::ArtifactTimelineWidget(QWidget *parent /*=nullptr*/)
    : QWidget(parent), impl_(new Impl()) {
  QElapsedTimer ctorTimer;
  ctorTimer.start();

  setWindowFlags(Qt::FramelessWindowHint);

  setWindowTitle("Timeline");
  setFocusPolicy(Qt::StrongFocus);
  setAccessibleName(QStringLiteral("Timeline"));
  setAccessibleDescription(QStringLiteral("Edit layers and keyframes over time"));
  setMinimumHeight(500);
  setBaseSize(1200, 500);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

  // auto iconView = new ArtifactTimelineIconView();
  // iconView->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
  // iconView->setFixedWidth(80);

  auto layerTreeView = new ArtifactLayerTimelinePanelWrapper();
  layerTreeView->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  impl_->layerTimelinePanel_ = layerTreeView;

  auto leftSplitter = new DraggableSplitter(Qt::Horizontal);
  // leftSplitter->addWidget(iconView);
  leftSplitter->addWidget(layerTreeView);
  leftSplitter->setStretchFactor(0, 0); // ACR fixed
  leftSplitter->setStretchFactor(1, 1); // Layer Panel flexible
  leftSplitter->setHandleWidth(4);
  impl_->layerTimelinePanelSurface_ = leftSplitter;

  auto leftHeader = new ArtifactTimeCodeWidget();             // Timecode
  auto searchBar = new ArtifactTimelineSearchBarWidget();     // Search
  auto searchModeCombo = new QComboBox();                     // Search mode
  searchModeCombo->setObjectName(QStringLiteral("timelineSearchModeCombo"));
  searchModeCombo->setAccessibleName(QStringLiteral("Timeline search mode"));
  searchModeCombo->setAccessibleDescription(
      QStringLiteral("Choose how timeline search results are applied"));
  auto displayModeCombo = new QComboBox();                    // Layer display mode
  displayModeCombo->setObjectName(QStringLiteral("timelineDisplayModeCombo"));
  displayModeCombo->setAccessibleName(QStringLiteral("Layer display mode"));
  displayModeCombo->setAccessibleDescription(
      QStringLiteral("Choose the timeline layer display mode"));
  auto densityCombo = new QComboBox();                        // Row density
  densityCombo->setObjectName(QStringLiteral("timelineDensityCombo"));
  densityCombo->setAccessibleName(QStringLiteral("Timeline row density"));
  densityCombo->setAccessibleDescription(
      QStringLiteral("Choose the vertical density of timeline rows"));
  auto globalSwitches = new ArtifactTimelineGlobalSwitches(); // AE Switches
  auto miniKeyEditorButton = new TimelineToolCallbackButton();
  miniKeyEditorButton->setObjectName(QStringLiteral("timelineMiniKeyEditorButton"));
  miniKeyEditorButton->setText(QStringLiteral("Mini"));
  miniKeyEditorButton->setToolTip(QStringLiteral(
      "Show a lightweight curve for the current property. Press Tab for the full Curve Editor."));
  miniKeyEditorButton->setCheckable(true);
  miniKeyEditorButton->setChecked(false);
  miniKeyEditorButton->setVisible(false);
  styleTimelineToolButton(miniKeyEditorButton);
  auto searchStatusLabel = new QLabel();
  auto keyframeStatusLabel = new QLabel();
  auto inputSurfaceStatusLabel = new QLabel();
  auto easingLabButton = new QToolButton();
  easingLabButton->setObjectName(QStringLiteral("timelineEasingLabButton"));
  auto keyPatternButton = new QToolButton();
  keyPatternButton->setObjectName(QStringLiteral("timelineKeyPatternButton"));
  auto keyframeAddButton = new QToolButton();
  keyframeAddButton->setObjectName(QStringLiteral("timelineKeyframeAddButton"));
  auto keyframeRemoveButton = new QToolButton();
  keyframeRemoveButton->setObjectName(QStringLiteral("timelineKeyframeRemoveButton"));
  auto keyframeCopyButton = new QToolButton();
  keyframeCopyButton->setObjectName(QStringLiteral("timelineKeyframeCopyButton"));
  auto keyframePasteButton = new QToolButton();
  keyframePasteButton->setObjectName(QStringLiteral("timelineKeyframePasteButton"));
  auto keyframeEaseCopyButton = new QToolButton();
  keyframeEaseCopyButton->setObjectName(QStringLiteral("timelineKeyframeEaseCopyButton"));
  auto keyframeEasePasteButton = new QToolButton();
  keyframeEasePasteButton->setObjectName(QStringLiteral("timelineKeyframeEasePasteButton"));
  auto keyframeSnippetButton = new QToolButton();
  keyframeSnippetButton->setObjectName(QStringLiteral("timelineKeyframeSnippetButton"));
  keyframeSnippetButton->setText(tt("timeline.snippet_button", "Snippet"));
  keyframeSnippetButton->setToolTip(tt("timeline.snippet_tip", "Save or apply named keyframe snippets"));
  styleTimelineToolButton(keyframeSnippetButton);
  auto keyframeEaseInButton = new QToolButton();
  keyframeEaseInButton->setObjectName(QStringLiteral("timelineKeyframeEaseInButton"));
  auto keyframeEaseOutButton = new QToolButton();
  keyframeEaseOutButton->setObjectName(QStringLiteral("timelineKeyframeEaseOutButton"));
  auto keyframeEaseInOutButton = new QToolButton();
  keyframeEaseInOutButton->setObjectName(QStringLiteral("timelineKeyframeEaseInOutButton"));
  easingLabButton->setText(QStringLiteral("Ease+"));
  easingLabButton->setToolTip(QStringLiteral("Open Easing Lab (Comparison Tool)"));
  easingLabButton->setAutoRaise(true);
  easingLabButton->setVisible(false);
  easingLabButton->setObjectName(QStringLiteral("timelineEasingLabButton"));
  keyPatternButton->setText(QStringLiteral("Pattern+"));
  keyPatternButton->setToolTip(QStringLiteral("Open Key Pattern Dialog"));
  keyPatternButton->setAutoRaise(true);
  keyPatternButton->setVisible(false);
  keyPatternButton->setObjectName(QStringLiteral("timelineKeyPatternButton"));
  keyframeAddButton->setText(QStringLiteral("+K"));
  keyframeAddButton->setToolTip(QStringLiteral("Add keyframe at playhead"));
  keyframeRemoveButton->setText(QStringLiteral("-K"));
  keyframeRemoveButton->setToolTip(QStringLiteral("Remove keyframe at playhead"));
  keyframeCopyButton->setText(QStringLiteral("Copy"));
  keyframeCopyButton->setToolTip(QStringLiteral("Copy selected keyframes"));
  keyframePasteButton->setText(QStringLiteral("Paste"));
  keyframePasteButton->setToolTip(QStringLiteral("Paste keyframes at playhead"));
  keyframeEaseCopyButton->setText(QStringLiteral("Ease Copy"));
  keyframeEaseCopyButton->setToolTip(QStringLiteral("Copy easing from the selected keyframes"));
  keyframeEasePasteButton->setText(QStringLiteral("Ease Paste"));
  keyframeEasePasteButton->setToolTip(QStringLiteral("Paste easing onto the selected keyframes"));
  styleTimelineToolButton(keyframeAddButton);
  styleTimelineToolButton(keyframeRemoveButton);
  styleTimelineToolButton(keyframeCopyButton);
  styleTimelineToolButton(keyframePasteButton);
  styleTimelineToolButton(keyframeEaseCopyButton);
  styleTimelineToolButton(keyframeEasePasteButton);
  keyframeEaseInButton->setText(QStringLiteral("Ease In"));
  keyframeEaseInButton->setToolTip(QStringLiteral("Apply Ease In to selected keyframes"));
  keyframeEaseOutButton->setText(QStringLiteral("Ease Out"));
  keyframeEaseOutButton->setToolTip(QStringLiteral("Apply Ease Out to selected keyframes"));
  keyframeEaseInOutButton->setText(QStringLiteral("Ease"));
  keyframeEaseInOutButton->setToolTip(QStringLiteral("Apply Ease In/Out to selected keyframes"));
  styleTimelineToolButton(keyframeEaseInButton);
  styleTimelineToolButton(keyframeEaseOutButton);
  styleTimelineToolButton(keyframeEaseInOutButton);
  setTimelineStudioToolIcon(miniKeyEditorButton,
                            QStringLiteral("timeline_switch_curve_editor"));
  setTimelineStudioToolIcon(easingLabButton,
                            QStringLiteral("timeline_keyframe_interpolation"));
  setTimelineStudioToolIcon(keyPatternButton,
                            QStringLiteral("timeline_keyframe_duplicate"));
  setTimelineStudioToolIcon(keyframeAddButton,
                            QStringLiteral("timeline_keyframe_add"));
  setTimelineStudioToolIcon(keyframeRemoveButton,
                            QStringLiteral("timeline_keyframe_remove"));
  setTimelineStudioToolIcon(keyframeCopyButton,
                            QStringLiteral("timeline_keyframe_copy"));
  setTimelineStudioToolIcon(keyframePasteButton,
                            QStringLiteral("timeline_keyframe_paste"));
  setTimelineStudioToolIcon(keyframeEaseCopyButton,
                            QStringLiteral("timeline_keyframe_copy"));
  setTimelineStudioToolIcon(keyframeEasePasteButton,
                            QStringLiteral("timeline_keyframe_paste"));
  auto currentLayerLabel = new QLabel();
  auto recentLayerLabel = new QLabel();
  auto frameSummaryLabel = new QLabel();
  auto zoomSummaryLabel = new QLabel();
  auto selectionSummaryLabel = new QLabel();

  impl_->searchBar_ = searchBar;
  impl_->searchStatusLabel_ = searchStatusLabel;
  impl_->keyframeStatusLabel_ = keyframeStatusLabel;
  impl_->inputSurfaceStatusLabel_ = inputSurfaceStatusLabel;
  impl_->easingLabButton_ = easingLabButton;
  impl_->keyPatternButton_ = keyPatternButton;
  impl_->keyframeEaseInButton_ = keyframeEaseInButton;
  impl_->keyframeEaseOutButton_ = keyframeEaseOutButton;
  impl_->keyframeEaseInOutButton_ = keyframeEaseInOutButton;
  impl_->keyframeEaseCopyButton_ = keyframeEaseCopyButton;
  impl_->keyframeEasePasteButton_ = keyframeEasePasteButton;
  impl_->currentLayerLabel_ = currentLayerLabel;
  impl_->recentLayerLabel_ = recentLayerLabel;
  impl_->frameSummaryLabel_ = frameSummaryLabel;
  impl_->zoomSummaryLabel_ = zoomSummaryLabel;
  impl_->selectionSummaryLabel_ = selectionSummaryLabel;
  impl_->globalSwitches_ = globalSwitches;
  impl_->timeCodeWidget_ = leftHeader;

  keyframeStatusLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  keyframeStatusLabel->setMinimumWidth(260);
  keyframeStatusLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  {
    QFont font = keyframeStatusLabel->font();
    font.setWeight(QFont::DemiBold);
    keyframeStatusLabel->setFont(font);
    QPalette pal = keyframeStatusLabel->palette();
    pal.setColor(QPalette::WindowText, QColor(255, 216, 148));
    keyframeStatusLabel->setPalette(pal);
  }
  keyframeStatusLabel->setCursor(Qt::PointingHandCursor);
  keyframeStatusLabel->setToolTip(
      QStringLiteral("Current keyframe navigation state. Left click: next. Right click: previous. F3 / Enter also jump through search hits or keyframes."));

  QObject::connect(searchBar, &ArtifactTimelineSearchBarWidget::searchTextChanged,
                   this, &ArtifactTimelineWidget::onSearchTextChanged);
  QObject::connect(searchBar, &ArtifactTimelineSearchBarWidget::searchNextRequested,
                   this, [this]() { jumpToSearchHit(+1); });
  QObject::connect(searchBar, &ArtifactTimelineSearchBarWidget::searchPrevRequested,
                   this, [this]() { jumpToSearchHit(-1); });
  QObject::connect(searchBar, &ArtifactTimelineSearchBarWidget::searchCleared,
                   this, [this]() { onSearchTextChanged(QString()); });
  auto *focusSearchShortcut = new QShortcut(
      ArtifactCore::ShortcutBindings::instance().shortcut(
          ArtifactCore::ShortcutId::TimelineFocusSearch),
      this);
  focusSearchShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(focusSearchShortcut, &QShortcut::activated, this, [searchBar]() {
    if (searchBar) {
      searchBar->focusSearch();
    }
  });
  impl_->focusSearchShortcut_ = focusSearchShortcut;
  auto *clearSearchShortcut = new QShortcut(
      ArtifactCore::ShortcutBindings::instance().shortcut(
          ArtifactCore::ShortcutId::TimelineClearSearch),
      this);
  clearSearchShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(clearSearchShortcut, &QShortcut::activated, this, [searchBar]() {
    if (searchBar && searchBar->hasSearchText()) {
      searchBar->clearSearch();
    }
  });
  impl_->clearSearchShortcut_ = clearSearchShortcut;
  auto *findNextShortcut = new QShortcut(QKeySequence(Qt::Key_F3), this);
  findNextShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(findNextShortcut, &QShortcut::activated, this, [this, searchBar]() {
    if (!impl_) {
      return;
    }
    if (searchBar && searchBar->hasSearchText()) {
      jumpToSearchHit(+1);
      return;
    }
    jumpToKeyframeHit(+1);
  });
  auto *findPrevShortcut = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F3), this);
  findPrevShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(findPrevShortcut, &QShortcut::activated, this, [this, searchBar]() {
    if (!impl_) {
      return;
    }
    if (searchBar && searchBar->hasSearchText()) {
      jumpToSearchHit(-1);
      return;
    }
    jumpToKeyframeHit(-1);
  });
  auto *findNextEnterShortcut = new QShortcut(QKeySequence(Qt::Key_Return), this);
  findNextEnterShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(findNextEnterShortcut, &QShortcut::activated, this,
                   [this, searchBar]() {
                     if (!impl_) {
                       return;
                     }
                     if (searchBar && searchBar->hasSearchText()) {
                       jumpToSearchHit(+1);
                       return;
                     }
                     jumpToKeyframeHit(+1);
                   });
  auto *findNextEnterPadShortcut = new QShortcut(QKeySequence(Qt::Key_Enter), this);
  findNextEnterPadShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(findNextEnterPadShortcut, &QShortcut::activated, this,
                   [this, searchBar]() {
                     if (!impl_) {
                       return;
                     }
                     if (searchBar && searchBar->hasSearchText()) {
                       jumpToSearchHit(+1);
                       return;
                     }
                     jumpToKeyframeHit(+1);
                   });
  auto *findPrevEnterShortcut = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Return), this);
  findPrevEnterShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(findPrevEnterShortcut, &QShortcut::activated, this,
                   [this, searchBar]() {
                     if (!impl_) {
                       return;
                     }
                     if (searchBar && searchBar->hasSearchText()) {
                       jumpToSearchHit(-1);
                       return;
                     }
                     jumpToKeyframeHit(-1);
                   });
  auto *findPrevEnterPadShortcut = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Enter), this);
  findPrevEnterPadShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(findPrevEnterPadShortcut, &QShortcut::activated, this,
                   [this, searchBar]() {
                     if (!impl_) {
                       return;
                     }
                     if (searchBar && searchBar->hasSearchText()) {
                       jumpToSearchHit(-1);
                       return;
                     }
                     jumpToKeyframeHit(-1);
                   });
  auto *tabCurveEditorShortcut = new QShortcut(QKeySequence(Qt::Key_Tab), this);
  tabCurveEditorShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(tabCurveEditorShortcut, &QShortcut::activated, this, [this]() {
    if (!impl_) {
      return;
    }
    QWidget *currentFocus = QApplication::focusWidget();
    if (impl_->graphEditorVisible_ && isGraphEditorFocusWidget(currentFocus)) {
      advanceGraphEditorFocus(false);
      return;
    }
    toggleGraphEditorMode(!impl_->graphEditorVisible_, Qt::ShortcutFocusReason);
  });
  auto *backtabCurveEditorShortcut =
      new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Tab), this);
  backtabCurveEditorShortcut->setContext(Qt::WidgetWithChildrenShortcut);
  QObject::connect(backtabCurveEditorShortcut, &QShortcut::activated, this,
                   [this]() {
                     if (!impl_ || !impl_->graphEditorVisible_) {
                       return;
                     }
                     if (isGraphEditorFocusWidget(QApplication::focusWidget())) {
                       advanceGraphEditorFocus(true);
                     }
                   });
  auto applyInterpolationShortcut =
      [this](const QKeySequence &sequence,
             const ArtifactCore::InterpolationType interpolation) {
        auto *shortcut = new QShortcut(sequence, this);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        QObject::connect(shortcut, &QShortcut::activated, this,
                         [this, interpolation]() {
                           applyInterpolationToSelectedKeyframes(interpolation);
                         });
      };
  const auto& shortcutBindings = ArtifactCore::ShortcutBindings::instance();
  applyInterpolationShortcut(shortcutBindings.shortcut(ArtifactCore::ShortcutId::TimelineEaseIn),
                             ArtifactCore::InterpolationType::EaseIn);
  applyInterpolationShortcut(shortcutBindings.shortcut(ArtifactCore::ShortcutId::TimelineEaseOut),
                             ArtifactCore::InterpolationType::EaseOut);
  applyInterpolationShortcut(
      shortcutBindings.shortcut(ArtifactCore::ShortcutId::TimelineEaseInOut),
      ArtifactCore::InterpolationType::EaseInOut);
  auto setToolShortcut = [this](ArtifactCore::ShortcutId id, ToolType type) {
    auto *shortcut = new QShortcut(
        ArtifactCore::ShortcutBindings::instance().shortcut(id), this);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(shortcut, &QShortcut::activated, this, [this, type]() {
      if (auto *app = ArtifactApplicationManager::instance()) {
        app->toolManager()->setActiveTool(type);
      }
    });
    return shortcut;
  };
  impl_->selectionToolShortcut_ = setToolShortcut(
      ArtifactCore::ShortcutId::TimelineSelectionTool, ToolType::Selection);
  impl_->handToolShortcut_ = setToolShortcut(
      ArtifactCore::ShortcutId::TimelineHandTool, ToolType::Hand);
  impl_->zoomToolShortcut_ = setToolShortcut(
      ArtifactCore::ShortcutId::TimelineZoomTool, ToolType::Zoom);
  impl_->rotateToolShortcut_ = setToolShortcut(
      ArtifactCore::ShortcutId::TimelineRotateTool, ToolType::Rotation);
  impl_->slideToolShortcut_ = setToolShortcut(
      ArtifactCore::ShortcutId::TimelineSlideTool, ToolType::Slide);
  searchModeCombo->addItem(QStringLiteral("All Visible"), static_cast<int>(SearchMatchMode::AllVisible));
  searchModeCombo->addItem(QStringLiteral("Highlight Only"), static_cast<int>(SearchMatchMode::HighlightOnly));
  searchModeCombo->addItem(QStringLiteral("Filter Only"), static_cast<int>(SearchMatchMode::FilterOnly));
  searchModeCombo->setCurrentIndex(2);
  searchModeCombo->setVisible(false);
  searchModeCombo->setMaximumWidth(0);
  searchModeCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  displayModeCombo->addItem(tt("timeline.display_mode_all_layers", "All Layers"), static_cast<int>(TimelineLayerDisplayMode::AllLayers));
  displayModeCombo->addItem(tt("timeline.display_mode_selected", "Selected"), static_cast<int>(TimelineLayerDisplayMode::SelectedOnly));
  displayModeCombo->addItem(tt("timeline.display_mode_animated", "Animated"), static_cast<int>(TimelineLayerDisplayMode::AnimatedOnly));
  displayModeCombo->addItem(tt("timeline.display_mode_keyframes_important", "Keyframes + Important"), static_cast<int>(TimelineLayerDisplayMode::ImportantAndKeyframed));
  displayModeCombo->addItem(tt("timeline.display_mode_keyframes_only", "Keyframes Only"), static_cast<int>(TimelineLayerDisplayMode::KeyframesOnly));
  displayModeCombo->addItem(tt("timeline.display_mode_audio", "Audio"), static_cast<int>(TimelineLayerDisplayMode::AudioOnly));
  displayModeCombo->addItem(tt("timeline.display_mode_video", "Video"), static_cast<int>(TimelineLayerDisplayMode::VideoOnly));
  displayModeCombo->addItem(tt("timeline.display_mode_modified_properties", "Modified Properties"),
                            static_cast<int>(TimelineLayerDisplayMode::ModifiedProperties));
  displayModeCombo->setItemIcon(
      0, QIcon(ArtifactCore::resolveIconPath(
             QStringLiteral("Studio/photo_filter.svg"))));
  displayModeCombo->setCurrentIndex(0);
  displayModeCombo->setToolTip(tt("timeline.display_mode_tip", "Choose which layer properties are shown in the timeline"));
  densityCombo->addItem(QStringLiteral("Compact"), 24);
  densityCombo->addItem(QStringLiteral("Normal"), 28);
  densityCombo->addItem(QStringLiteral("Comfortable"), 36);
  densityCombo->setCurrentIndex(2);
  densityCombo->setVisible(false);
  densityCombo->setMaximumWidth(0);
  densityCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  QObject::connect(searchModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                   [this, layerTreeView, searchModeCombo](int index) {
                     if (!layerTreeView || searchModeCombo->count() <= 0) {
                       return;
                     }
                     const int dataIndex = std::clamp(index, 0, searchModeCombo->count() - 1);
                     const auto mode = static_cast<SearchMatchMode>(
                         searchModeCombo->itemData(dataIndex).toInt());
                     layerTreeView->setSearchMatchMode(mode);
                     updateSearchState();
                   });
  QObject::connect(displayModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                   [layerTreeView, displayModeCombo](int index) {
                     if (!layerTreeView || displayModeCombo->count() <= 0) {
                       return;
                     }
                     const int dataIndex = std::clamp(index, 0, displayModeCombo->count() - 1);
                    const auto mode = static_cast<TimelineLayerDisplayMode>(
                        displayModeCombo->itemData(dataIndex).toInt());
                     layerTreeView->setDisplayMode(mode);
                   });
  QObject::connect(densityCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                   [layerTreeView, densityCombo](int index) {
                     if (!layerTreeView || densityCombo->count() <= 0) {
                       return;
                     }
                     const int dataIndex = std::clamp(index, 0, densityCombo->count() - 1);
                     const int rowHeight = densityCombo->itemData(dataIndex).toInt();
                     layerTreeView->setRowHeight(rowHeight);
                   });
  leftHeader->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  searchBar->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  searchBar->setMinimumWidth(220);
  searchBar->setFixedWidth(280);
  searchModeCombo->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  searchModeCombo->setMinimumWidth(120);
  displayModeCombo->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  displayModeCombo->setMinimumWidth(136);
  densityCombo->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  densityCombo->setMinimumWidth(98);
  searchStatusLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  searchStatusLabel->setMinimumWidth(90);
  searchStatusLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  {
    QPalette pal = searchStatusLabel->palette();
    pal.setColor(QPalette::WindowText, QColor(169, 183, 198));
    searchStatusLabel->setPalette(pal);
  }
  searchStatusLabel->setCursor(Qt::PointingHandCursor);
  searchStatusLabel->setMaximumHeight(24);
  searchStatusLabel->setText("");
  searchStatusLabel->setToolTip(
      QStringLiteral("Click to jump between search hits. Enter / F3 jump forward, Shift+Enter / Shift+F3 jump backward."));
  keyframeStatusLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  keyframeStatusLabel->setMinimumWidth(180);
  keyframeStatusLabel->setMaximumHeight(24);
  keyframeStatusLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  {
    QPalette pal = keyframeStatusLabel->palette();
    pal.setColor(QPalette::WindowText, QColor(168, 214, 255));
    keyframeStatusLabel->setPalette(pal);
  }
  keyframeStatusLabel->setCursor(Qt::PointingHandCursor);
  keyframeStatusLabel->setToolTip(
      QStringLiteral("Click to jump between selected keyframes. Enter / F3 jump forward, Shift+Enter / Shift+F3 jump backward. Shortcuts: Shift+J/K jump to first/last keyframe, Ctrl+PageUp/PageDown jump to previous/next keyframe."));
  keyframeStatusLabel->setText("");
  keyframeStatusLabel->setVisible(false);
  inputSurfaceStatusLabel->setObjectName(QStringLiteral("timelineInputSurfaceStatusLabel"));
  inputSurfaceStatusLabel->setAccessibleName(QStringLiteral("Timeline input surface status"));
  inputSurfaceStatusLabel->setAccessibleDescription(
      QStringLiteral("Shows real-time, step, armed, and pending input state."));
  inputSurfaceStatusLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  inputSurfaceStatusLabel->setMinimumWidth(132);
  inputSurfaceStatusLabel->setVisible(false);
  inputSurfaceStatusLabel->setMaximumHeight(24);
  inputSurfaceStatusLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  inputSurfaceStatusLabel->setPalette([&]() {
    QPalette pal = inputSurfaceStatusLabel->palette();
    pal.setColor(QPalette::WindowText, QColor(189, 220, 190));
    return pal;
  }());
  currentLayerLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  currentLayerLabel->setMinimumWidth(160);
  currentLayerLabel->setMaximumHeight(24);
  currentLayerLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  {
    QFont font = currentLayerLabel->font();
    font.setWeight(QFont::DemiBold);
    currentLayerLabel->setFont(font);
    QPalette pal = currentLayerLabel->palette();
    pal.setColor(QPalette::WindowText, QColor(191, 224, 255));
    currentLayerLabel->setPalette(pal);
  }
  currentLayerLabel->setText("");
  currentLayerLabel->setVisible(false);
  recentLayerLabel = new QLabel();
  recentLayerLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  recentLayerLabel->setMinimumWidth(280);
  recentLayerLabel->setMaximumHeight(24);
  recentLayerLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  {
    QFont font = recentLayerLabel->font();
    font.setWeight(QFont::DemiBold);
    recentLayerLabel->setFont(font);
    QPalette pal = recentLayerLabel->palette();
    pal.setColor(QPalette::WindowText, QColor(192, 206, 255));
    recentLayerLabel->setPalette(pal);
  }
  recentLayerLabel->setText("");
  recentLayerLabel->setVisible(false);
  frameSummaryLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  frameSummaryLabel->setMinimumWidth(180);
  frameSummaryLabel->setMaximumHeight(24);
  frameSummaryLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  {
    QFont font = frameSummaryLabel->font();
    font.setWeight(QFont::DemiBold);
    frameSummaryLabel->setFont(font);
    QPalette pal = frameSummaryLabel->palette();
    pal.setColor(QPalette::WindowText, QColor(255, 216, 153));
    frameSummaryLabel->setPalette(pal);
  }
  frameSummaryLabel->setText("");
  frameSummaryLabel->setVisible(false);
  zoomSummaryLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  zoomSummaryLabel->setMinimumWidth(92);
  zoomSummaryLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  {
    QFont font = zoomSummaryLabel->font();
    font.setWeight(QFont::DemiBold);
    zoomSummaryLabel->setFont(font);
    QPalette pal = zoomSummaryLabel->palette();
    pal.setColor(QPalette::WindowText, QColor(186, 219, 255));
    zoomSummaryLabel->setPalette(pal);
  }
   zoomSummaryLabel->setText(QStringLiteral("Zoom: 100%"));
  // Hide zoom percentage label on the left header — user prefers it not shown.
   zoomSummaryLabel->setVisible(false);
  currentLayerLabel->setCursor(Qt::PointingHandCursor);
  currentLayerLabel->setToolTip(QStringLiteral("Click to focus the current layer and scroll it into view."));
  recentLayerLabel->setCursor(Qt::PointingHandCursor);
  recentLayerLabel->setToolTip(QStringLiteral("Click to jump to the most recent layer name."));
  frameSummaryLabel->setCursor(Qt::PointingHandCursor);
  frameSummaryLabel->setToolTip(QStringLiteral("Click to center the playhead in the timeline."));
  zoomSummaryLabel->setCursor(Qt::PointingHandCursor);
  zoomSummaryLabel->setToolTip(QStringLiteral("Click to restore the current viewport to the playhead."));
  selectionSummaryLabel->setCursor(Qt::PointingHandCursor);
  selectionSummaryLabel->setToolTip(QStringLiteral("Click to focus the current selection in the timeline."));
  selectionSummaryLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  selectionSummaryLabel->setMinimumWidth(220);
  selectionSummaryLabel->setMaximumHeight(24);
  selectionSummaryLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  {
    QFont font = selectionSummaryLabel->font();
    font.setWeight(QFont::DemiBold);
    selectionSummaryLabel->setFont(font);
    QPalette pal = selectionSummaryLabel->palette();
    pal.setColor(QPalette::WindowText, QColor(203, 232, 176));
    selectionSummaryLabel->setPalette(pal);
  }
  selectionSummaryLabel->setText("");
  selectionSummaryLabel->setVisible(false);
  globalSwitches->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  globalSwitches->setFixedWidth(globalSwitches->sizeHint().width());

  auto searchBarLayout = new QHBoxLayout();
  searchBarLayout->setSpacing(6);
  searchBarLayout->setContentsMargins(16, 0, 16, 0);
  searchBarLayout->addWidget(leftHeader);
  searchBarLayout->addWidget(searchBar);
  searchBarLayout->addWidget(displayModeCombo);
  searchBarLayout->addWidget(densityCombo);
  searchBarLayout->addWidget(searchStatusLabel);
  searchBarLayout->addWidget(keyframeStatusLabel);
  searchBarLayout->addWidget(inputSurfaceStatusLabel);
  searchBarLayout->addWidget(easingLabButton);
  searchBarLayout->addWidget(keyPatternButton);
  searchBarLayout->addStretch(1);
  searchBarLayout->setStretch(0, 0);
  searchBarLayout->setStretch(1, 0);
  searchBarLayout->setStretch(2, 0);
  searchBarLayout->setStretch(3, 0);
  searchBarLayout->setStretch(4, 0);
  searchBarLayout->setStretch(5, 0);
  searchBarLayout->setStretch(6, 0);
  searchBarLayout->setStretch(7, 0);
  searchBarLayout->setStretch(8, 1);
  searchBarLayout->setStretch(9, 0);

  // Subscribe to global timeline switches via EventBus
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineShyChangedEvent>([this](const TimelineShyChangedEvent& e) {
        QMetaObject::invokeMethod(this, [this, e]() { onShyChanged(e.shy); }, Qt::QueuedConnection);
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineGraphEditorToggledEvent>(
          [this](const TimelineGraphEditorToggledEvent &event) {
            const auto applyMode = [this, active = event.enabled]() {
                  if (!impl_ || !impl_->curveEditor_) {
                    return;
                  }
                  const bool modeChanged = impl_->graphEditorVisible_ != active;
                  if (modeChanged && impl_->mainSplitter_) {
                    const auto sizes = impl_->mainSplitter_->sizes();
                    if (!sizes.isEmpty()) {
                      (active ? impl_->timelineLeftWidth_ : impl_->curveLeftWidth_) = sizes.front();
                    }
                    impl_->timelineLeftPanel_->setMinimumWidth(active ? 240 : 360);
                    const int total = impl_->mainSplitter_->width();
                    const int remembered = active ? impl_->curveLeftWidth_ : impl_->timelineLeftWidth_;
                    const int leftWidth = remembered > 0 ? remembered : total * (active ? 26 : 44) / 100;
                    impl_->mainSplitter_->setStretchFactor(0, active ? 26 : 44);
                    impl_->mainSplitter_->setStretchFactor(1, active ? 74 : 56);
                    impl_->mainSplitter_->setSizes({leftWidth, std::max(480, total - leftWidth)});
                    // Curve mode owns the full-width toolbar and overview.
                    // Preserve the normal timeline's ruler/work-area layout.
                    impl_->curveToolbar_->setVisible(active);
                    impl_->scrubBar_->setVisible(!active);
                    impl_->workArea_->setVisible(!active);
                    impl_->leftNavigatorSpacer_->setVisible(!active);
                    impl_->navigator_->setFixedHeight(Accessibility::scaledSize(
                        active ? 40 : kTimelineTopRowHeight));
                    if (active) {
                      impl_->timelineLayout_->insertWidget(
                          impl_->timelineLayout_->count() - 1, impl_->navigator_);
                    } else if (auto* rightLayout = qobject_cast<QVBoxLayout*>(impl_->rightPanel_->layout())) {
                      rightLayout->addWidget(impl_->navigator_);
                    }
                    impl_->navigator_->show();
                  }
                  impl_->graphEditorVisible_ = active;
                  if (impl_->timelineModeButton_) {
                    impl_->timelineModeButton_->setChecked(!active);
                  }
                  if (impl_->curveModeButton_) {
                    impl_->curveModeButton_->setChecked(active);
                  }
                  if (impl_->timelineModeStack_) {
                    impl_->timelineModeStack_->setCurrentWidget(
                        active ? impl_->curveEditorPage_
                               : (impl_->gpuTimelinePreviewEnabled_
                                      ? impl_->timelineGpuPage_
                                      : impl_->timelinePainterPage_));
                  }
                  if (active && impl_->gpuCurveWindow_) {
                    const bool gpuReady = impl_->gpuCurveWindow_->isGpuReady() ||
                                          impl_->gpuCurveWindow_->initialize();
                    setTimelineRightPanelCurveGpuEnabled(impl_->rightPanel_,
                                                         gpuReady);
                    if (gpuReady) {
                      syncGpuCurveSnapshot();
                    }
                  }
                  if (impl_->rightPanel_) {
                    setTimelineRightPanelPlayheadOverlayEnabled(
                        impl_->rightPanel_,
                        !active && !impl_->gpuTimelinePreviewEnabled_);
                  }
                  if (impl_->curvePropertyPanel_) {
                    impl_->curvePropertyPanel_->setVisible(active);
                  }
                  if (impl_->layerTimelinePanelSurface_) {
                    impl_->layerTimelinePanelSurface_->setVisible(!active);
                  }
                  if (!active) {
                    impl_->curveEditorDragging_ = false;
                    impl_->focusedCurveTrackIndex_ = -1;
                    impl_->curveFocusPinned_ = false;
                    impl_->curveShowAllChannels_ = false;
                    if (impl_->curveEditorRefreshTimer_) {
                      impl_->curveEditorRefreshTimer_->stop();
                    }
                  } else {
                    impl_->graphEditorNeedsFit_ = true;
                  }
                  if (active) {
                    refreshCurveEditorTracks();
                  }
                };
            if (QThread::currentThread() == thread()) {
              applyMode();
            } else {
              QMetaObject::invokeMethod(this, applyMode, Qt::QueuedConnection);
            }
          }));
  // Migrated to EventBus — subscribe to TimelineVisibleRowsChangedEvent instead
  // of the Qt visibleRowsChanged signal, so the connection survives widget
  // identity changes and avoids Qt signal cross-threading issues.
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineVisibleRowsChangedEvent>(
          [this, layerTreeView, displayModeCombo](const TimelineVisibleRowsChangedEvent &) {
            QMetaObject::invokeMethod(this, [this, layerTreeView, displayModeCombo]() {
              const int modeIndex = displayModeCombo->findData(
                  static_cast<int>(layerTreeView->displayMode()));
              if (modeIndex >= 0 && modeIndex != displayModeCombo->currentIndex()) {
                const QSignalBlocker blocker(displayModeCombo);
                displayModeCombo->setCurrentIndex(modeIndex);
              }
              refreshTracks();
              updateSelectionState();
              updateSearchState();
            }, Qt::QueuedConnection);
          }));

  auto headerWidget = new QWidget();
  headerWidget->setObjectName(QStringLiteral("timelineHeaderWidget"));
  headerWidget->setLayout(searchBarLayout);
  headerWidget->setFixedHeight(Accessibility::scaledSize(kTimelineHeaderRowHeight));
  QFont headerFont = headerWidget->font();
  headerFont.setPointSizeF(std::max(10.0, headerFont.pointSizeF()));
  headerWidget->setFont(headerFont);
  {
    QPalette pal = headerWidget->palette();
    pal.setColor(QPalette::Window, QColor(35, 39, 43));
    headerWidget->setPalette(pal);
    headerWidget->setAutoFillBackground(true);
  }

  auto *currentLayerClickFilter = new TimelineStatusClickFilter(
      currentLayerLabel, [this]() {
        ArtifactAbstractLayerPtr currentLayer;
        if (auto *app = ArtifactApplicationManager::instance()) {
          if (auto *selection = app->layerSelectionManager()) {
            currentLayer = selection->currentLayer();
          }
        }
        if (!currentLayer) {
          return;
        }
        if (auto *svc = ArtifactProjectService::instance()) {
          svc->selectLayer(currentLayer->id());
        }
        if (impl_ && impl_->layerTimelinePanel_) {
          impl_->layerTimelinePanel_->scrollToLayer(currentLayer->id());
        }
      },
      headerWidget);
  currentLayerLabel->installEventFilter(currentLayerClickFilter);

  auto *recentLayerClickFilter = new TimelineStatusClickFilter(
      recentLayerLabel, [this]() {
        if (!impl_ || !impl_->recentLayerNames_.isEmpty()) {
          if (auto *svc = ArtifactProjectService::instance()) {
            const auto name = impl_->recentLayerNames_.front();
            if (auto composition = svc->currentComposition().lock()) {
              const auto layers = composition->allLayer();
              for (const auto &layer : layers) {
                if (layer && layer->layerName() == name) {
                  svc->selectLayer(layer->id());
                  if (impl_ && impl_->layerTimelinePanel_) {
                    impl_->layerTimelinePanel_->scrollToLayer(layer->id());
                  }
                  break;
                }
              }
            }
          }
        }
      },
      headerWidget);
  recentLayerLabel->installEventFilter(recentLayerClickFilter);

  auto *keyframeStatusClickFilter = new SearchStatusClickFilter(
      keyframeStatusLabel, [this]() { jumpToKeyframeHit(+1); },
      [this]() { jumpToKeyframeHit(-1); }, headerWidget);
  keyframeStatusLabel->installEventFilter(keyframeStatusClickFilter);

  auto *selectionSummaryClickFilter = new TimelineStatusClickFilter(
      selectionSummaryLabel, [this]() {
        QSet<ArtifactAbstractLayerPtr> selectedLayers;
        ArtifactAbstractLayerPtr currentLayer;
        LayerID targetLayerId;
        QString targetPropertyPath;
        if (impl_ && impl_->painterTrackView_) {
          const auto selectedMarkers = impl_->painterTrackView_->selectedKeyframeMarkers();
          if (const auto areaContext = selectedAreaContext(
                  impl_->painterTrackView_->keyframeMarkersView(), selectedMarkers)) {
            targetLayerId = areaContext->first;
            targetPropertyPath = areaContext->second;
          }
        }
        if (auto *app = ArtifactApplicationManager::instance()) {
          if (auto *selection = app->layerSelectionManager()) {
            currentLayer = selection->currentLayer();
            selectedLayers = selection->selectedLayers();
          }
        }
        if (targetLayerId.isNil() && currentLayer) {
          targetLayerId = currentLayer->id();
        } else if (targetLayerId.isNil() && !selectedLayers.isEmpty()) {
          targetLayerId = (*selectedLayers.begin())->id();
        }
        if (targetLayerId.isNil()) {
          return;
        }
        if (auto *svc = ArtifactProjectService::instance()) {
          svc->selectLayer(targetLayerId);
        }
        if (impl_ && impl_->layerTimelinePanel_) {
          impl_->layerTimelinePanel_->scrollToLayer(targetLayerId);
        }
        if (impl_ && impl_->painterTrackView_ && !targetPropertyPath.isEmpty()) {
          impl_->painterTrackView_->setKeyframeContext(targetLayerId, targetPropertyPath);
          updateSelectionState();
          updateKeyframeState();
        }
      },
      headerWidget);
  selectionSummaryLabel->installEventFilter(selectionSummaryClickFilter);

  auto *frameSummaryClickFilter = new TimelineStatusClickFilter(
      frameSummaryLabel, [this]() {
        if (!impl_ || !impl_->painterTrackView_) {
          return;
        }
        const double frame = impl_->currentFrame_;
        const double ppf = std::max(0.01, impl_->painterTrackView_->pixelsPerFrame());
        const double centeredOffset = std::max(
            0.0, frame * ppf - static_cast<double>(impl_->painterTrackView_->width()) * 0.5);
        syncTimelineHorizontalOffset(centeredOffset);
        impl_->painterTrackView_->setFocus(Qt::MouseFocusReason);
        if (impl_->scrubBar_) {
          impl_->scrubBar_->setFocus(Qt::MouseFocusReason);
        }
      },
      headerWidget);
  frameSummaryLabel->installEventFilter(frameSummaryClickFilter);

  auto *zoomSummaryClickFilter = new TimelineStatusClickFilter(
      zoomSummaryLabel, [this]() {
        if (!impl_ || !impl_->painterTrackView_) {
          return;
        }
        syncTimelineViewportFromNavigator();
        impl_->painterTrackView_->setFocus(Qt::MouseFocusReason);
      },
      headerWidget);
  zoomSummaryLabel->installEventFilter(zoomSummaryClickFilter);

  auto *searchStatusClickFilter = new SearchStatusClickFilter(
      searchStatusLabel, [this]() { jumpToSearchHit(+1); },
      [this]() { jumpToSearchHit(-1); }, headerWidget);
  searchStatusLabel->installEventFilter(searchStatusClickFilter);

  QObject::connect(easingLabButton, &QToolButton::clicked, this, [this]() {
    if (!impl_ || !impl_->painterTrackView_) {
      return;
    }
    const auto markers = impl_->painterTrackView_->selectedKeyframeMarkers();
    if (markers.isEmpty()) {
      return;
    }
    
    auto comp = safeCompositionLookup(impl_->compositionId_);
    if (!comp) return;
    const auto initialInterpolation =
        selectedKeyframeInterpolationType(comp, markers);

    auto *dialog = new EasingLabDialog(this, [this, markers, comp](ArtifactCore::InterpolationType type) {
       applyInterpolationToSelectedKeyframesImpl(comp, markers, type);
       refreshTracks();
       updateKeyframeState();
    }, initialInterpolation);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
  });

  QObject::connect(keyPatternButton, &QToolButton::clicked, this,
                   [this, keyPatternButton]() {
                     QMenu menu(keyPatternButton);
                     QAction* patternAction =
                         menu.addAction(QStringLiteral("Generate Key Pattern..."));
                     QAction* bakeAction = menu.addAction(
                         QStringLiteral("Bake Animation Layers Over Work Area"));
                     QAction* fringeAction = menu.addAction(
                         QStringLiteral("Generate Keyframe Fringe"));
                     QAction* chosen = menu.exec(keyPatternButton->mapToGlobal(
                         QPoint(0, keyPatternButton->height())));
                     if (chosen == patternAction) {
                       showKeyPatternDialog();
                       return;
                     }
                     if (chosen == fringeAction) {
                       const auto composition = safeCompositionLookup(impl_->compositionId_);
                       const auto selectedMarkers = impl_->painterTrackView_
                                                        ? impl_->painterTrackView_->selectedKeyframeMarkers()
                                                        : QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>{};
                       if (!composition || selectedMarkers.isEmpty()) {
                         timelineDebugMessage(
                             QStringLiteral("Select keyframes before generating a fringe."));
                         return;
                       }
                       struct FringeRange { qint64 first = std::numeric_limits<qint64>::max(); qint64 last = std::numeric_limits<qint64>::min(); };
                       QHash<QString, FringeRange> ranges;
                       QVector<KeyframePropertyRef> refs;
                       QSet<QString> seenRefs;
                       const double fps = timelineFrameRateFallback(composition);
                       for (const auto& marker : selectedMarkers) {
                         const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
                         const QString key = QStringLiteral("%1|%2").arg(marker.layerId.toString(), marker.propertyPath);
                         auto& range = ranges[key];
                         range.first = std::min(range.first, frame);
                         range.last = std::max(range.last, frame);
                         if (!seenRefs.contains(key)) {
                           refs.push_back({marker.layerId, marker.propertyPath});
                           seenRefs.insert(key);
                         }
                       }
                       const auto before = captureKeyframePropertySnapshots(composition, refs);
                       int generated = 0;
                       for (const auto& ref : refs) {
                         const auto layer = composition->layerById(ref.layerId);
                         const auto property = layer ? findLayerPropertyByPath(layer, ref.propertyPath) : nullptr;
                         if (!property) continue;
                         const auto range = ranges.value(QStringLiteral("%1|%2").arg(ref.layerId.toString(), ref.propertyPath));
                         const auto keyframes = property->getKeyFrames();
                         const auto addFringe = [&](const qint64 frame) {
                           if (frame < composition->frameRange().start() || frame > composition->frameRange().end()) return false;
                           const RationalTime time(frame, static_cast<int64_t>(std::llround(fps)));
                           if (property->hasKeyFrameAt(time)) return false;
                           const ArtifactCore::KeyFrame* source = nullptr;
                           for (const auto& keyframe : keyframes) {
                             const qint64 keyFrame = keyframe.time.rescaledTo(static_cast<int64_t>(std::llround(fps)));
                             if (keyFrame == (frame < range.first ? range.first : range.last)) { source = &keyframe; break; }
                           }
                           if (!source) return false;
                           property->addKeyFrame(time, source->value);
                           return true;
                         };
                         generated += addFringe(range.first - 1) ? 1 : 0;
                         generated += addFringe(range.last + 1) ? 1 : 0;
                       }
                       if (generated > 0) {
                         const auto after = captureKeyframePropertySnapshots(composition, refs);
                          if (auto* undo = UndoManager::instance()) {
                            if (!undo->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
                                QStringLiteral("Generate Keyframe Fringe"),
                                TimelineKeyframeSnapshotCommand::Operation{
                                [composition, after]() {
                                  return applyKeyframePropertySnapshots(composition, after);
                                }},
                                TimelineKeyframeSnapshotCommand::Operation{
                                [composition, before]() {
                                  return applyKeyframePropertySnapshots(composition, before);
                                }}))) {
                              applyKeyframePropertySnapshots(composition, before);
                              generated = 0;
                            }
                          }
                         refreshTracks();
                         refreshCurveEditorTracks();
                         updateKeyframeState();
                       }
                       timelineDebugMessage(
                           QStringLiteral("Generated %1 fringe keyframe%2.").arg(generated).arg(generated == 1 ? QString() : QStringLiteral("s")));
                       return;
                     }
                     if (chosen != bakeAction) {
                       return;
                     }

                     const auto composition = safeCompositionLookup(impl_->compositionId_);
                     if (!composition) {
                       return;
                     }
                     auto* app = ArtifactApplicationManager::instance();
                     auto* selection = app ? app->layerSelectionManager() : nullptr;
                     const auto layers = selectedTimelineLayers(selection);
                     const auto range = composition->workAreaRange();
                     if (layers.isEmpty() || !range.isValid() || range.isEmpty()) {
                       timelineDebugMessage(
                           QStringLiteral("Select at least one layer and a valid work area before baking."));
                       return;
                     }
                     int bakedCount = 0;
                     auto* undo = UndoManager::instance();
                     auto bakeMacro = undo
                                          ? std::make_unique<MacroUndoCommand>(
                                                QStringLiteral("Bake Animation Layers"))
                                          : nullptr;
                     for (const auto& layer : layers) {
                       if (!layer) {
                         continue;
                       }
                       const QJsonObject before = layer->animationLayersSnapshot();
                       layer->bakeAnimationLayersOverRange(range.start(), range.end());
                       const QJsonObject after = layer->animationLayersSnapshot();
                       if (before == after) {
                         continue;
                       }
                        if (undo) {
                          layer->restoreAnimationLayersSnapshot(before);
                          bakeMacro->addChild(
                              std::make_unique<AnimationLayerStackSnapshotCommand>(
                                  layer, before, after));
                        }
                       ++bakedCount;
                     }
                     if (undo && bakedCount > 0 &&
                         !undo->push(std::move(bakeMacro))) {
                       bakedCount = 0;
                     }
                     if (bakedCount > 0) {
                       refreshTracks();
                       refreshCurveEditorTracks();
                       updateKeyframeState();
                       updateSelectionState();
                     }
                     timelineDebugMessage(
                         QStringLiteral("Baked animation layers for %1 selected layer%2.")
                             .arg(bakedCount)
                             .arg(bakedCount == 1 ? QString() : QStringLiteral("s")));
                   });
  QObject::connect(keyframeAddButton, &QToolButton::clicked, this,
                   [this]() { addKeyframeAtPlayhead(); });
  QObject::connect(keyframeRemoveButton, &QToolButton::clicked, this,
                   [this]() { removeKeyframeAtPlayhead(); });
  QObject::connect(keyframeCopyButton, &QToolButton::clicked, this,
                   [this]() { copySelectedKeyframes(); });
  QObject::connect(keyframePasteButton, &QToolButton::clicked, this,
                   [this]() { pasteKeyframesAtPlayhead(); });
  QObject::connect(keyframeEaseCopyButton, &QToolButton::clicked, this,
                   [this]() { copySelectedKeyframeEasing(); });
  QObject::connect(keyframeEasePasteButton, &QToolButton::clicked, this,
                   [this]() { pasteKeyframeEasingToSelectedKeyframes(); });
  QObject::connect(keyframeSnippetButton, &QToolButton::clicked, this,
                   [this, keyframeSnippetButton]() {
                     QMenu menu(keyframeSnippetButton);
                     QAction *save = menu.addAction(
                         tt("timeline.snippet_save_selected", "Save Selected As..."));
                     menu.addSeparator();
                     for (const auto &name : impl_->keyframeSnippets_.keys()) {
                       QAction *apply = menu.addAction(
                           tt("timeline.snippet_apply", "Apply: %1").arg(name));
                       QObject::connect(apply, &QAction::triggered, this,
                                        [this, name]() { applyKeyframeSnippet(name); });
                       QAction *remove = menu.addAction(
                           tt("timeline.snippet_delete", "Delete: %1").arg(name));
                       QObject::connect(remove, &QAction::triggered, this,
                                        [this, name]() { removeKeyframeSnippet(name); });
                     }
                     QAction *chosen = menu.exec(keyframeSnippetButton->mapToGlobal(
                         QPoint(0, keyframeSnippetButton->height())));
                     if (chosen != save) {
                       return;
                     }
                     bool accepted = false;
                     const QString name = QInputDialog::getText(
                         this, QStringLiteral("Keyframe Snippet"),
                         QStringLiteral("Name:"), QLineEdit::Normal,
                         QString(), &accepted);
                     if (accepted) {
                       saveKeyframeSnippet(name);
                     }
                   });
  QObject::connect(keyframeEaseInButton, &QToolButton::clicked, this, [this]() {
    applyInterpolationToSelectedKeyframes(ArtifactCore::InterpolationType::EaseIn);
  });
  QObject::connect(keyframeEaseOutButton, &QToolButton::clicked, this, [this]() {
    applyInterpolationToSelectedKeyframes(ArtifactCore::InterpolationType::EaseOut);
  });
  QObject::connect(keyframeEaseInOutButton, &QToolButton::clicked, this, [this]() {
    applyInterpolationToSelectedKeyframes(ArtifactCore::InterpolationType::EaseInOut);
  });

  auto leftTopSpacer = new QWidget();
  leftTopSpacer->setObjectName(QStringLiteral("timelineLeftTopSpacer"));
  // The left toolbar and right ruler are peers. The former 16px spacer pushed
  // only the left side down and produced the visibly staggered top corner.
  leftTopSpacer->setFixedHeight(0);
  leftTopSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  leftTopSpacer->setAutoFillBackground(true);
  {
    QPalette palette = leftTopSpacer->palette();
    palette.setColor(QPalette::Window, QColor(35, 39, 43));
    leftTopSpacer->setPalette(palette);
  }
  auto *timelineModeButton = impl_->timelineModeButton_ =
      new TimelineToolCallbackButton(headerWidget);
  auto *curveModeButton = impl_->curveModeButton_ =
      new TimelineToolCallbackButton(headerWidget);
  timelineModeButton->setObjectName(QStringLiteral("timelineModeTimelineButton"));
  curveModeButton->setObjectName(QStringLiteral("timelineModeCurveEditorButton"));
  for (auto *button : {timelineModeButton, curveModeButton}) {
    button->setProperty("timelineModeSegment", true);
    styleTimelineToolButton(button);
    button->setCheckable(true);
    button->setAutoExclusive(true);
    button->setAutoRaise(false);
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    button->setFixedHeight(Accessibility::scaledSize(34));
    QPalette palette = button->palette();
    const auto& theme = ArtifactCore::currentDCCTheme();
    palette.setColor(QPalette::Button,
                     QColor(theme.secondaryBackgroundColor).lighter(108));
    palette.setColor(QPalette::ButtonText, QColor(theme.textColor));
    palette.setColor(QPalette::Highlight, QColor(theme.accentColor));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    button->setPalette(palette);
  }
  timelineModeButton->setText(QStringLiteral("Timeline"));
  timelineModeButton->setToolTip(
      QStringLiteral("Show the standard timeline (Ctrl+G)"));
  timelineModeButton->setAccessibleName(QStringLiteral("Timeline mode"));
  timelineModeButton->setAccessibleDescription(
      QStringLiteral("Switch from the curve editor to the standard timeline"));
  timelineModeButton->setChecked(true);
  timelineModeButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  timelineModeButton->setFixedWidth(Accessibility::scaledSize(108));
  timelineModeButton->setCallback(
      [this]() { toggleGraphEditorMode(false, Qt::MouseFocusReason); });
  curveModeButton->setText(QStringLiteral("Curve Editor"));
  curveModeButton->setToolTip(
      QStringLiteral("Show the curve editor (Ctrl+G)"));
  curveModeButton->setAccessibleName(QStringLiteral("Curve Editor mode"));
  curveModeButton->setAccessibleDescription(
      QStringLiteral("Switch from the standard timeline to the curve editor"));
  curveModeButton->setChecked(false);
  curveModeButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  curveModeButton->setFixedWidth(Accessibility::scaledSize(128));
  curveModeButton->setCallback(
      [this]() { toggleGraphEditorMode(true, Qt::MouseFocusReason); });
  searchBarLayout->insertWidget(3, timelineModeButton);
  searchBarLayout->insertWidget(4, curveModeButton);

  auto addTransportButton = [headerWidget, searchBarLayout](
                                const QString &iconName,
                                const QString &toolTip,
                                std::function<void()> callback) {
    auto *button = new TimelineToolCallbackButton(headerWidget);
    button->setProperty("timelineTransportButton", true);
    styleTimelineToolButton(button);
    button->setIcon(QIcon(ArtifactCore::resolveIconPath(
        QStringLiteral("Studio/%1.svg").arg(iconName))));
    const int iconSize = Accessibility::scaledSize(22);
    button->setIconSize(QSize(iconSize, iconSize));
    button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    button->setFixedSize(Accessibility::scaledSize(36),
                         Accessibility::scaledSize(34));
    button->setToolTip(toolTip);
    button->setAccessibleName(toolTip);
    button->setAccessibleDescription(
        QStringLiteral("Timeline playback control: %1").arg(toolTip));
    button->setCallback(std::move(callback));
    searchBarLayout->addWidget(button);
  };
  addTransportButton(QStringLiteral("playback_start"),
                     QStringLiteral("Go to composition start"), []() {
                       if (auto *playback = ArtifactPlaybackService::instance()) {
                         playback->goToStartFrame();
                       }
                     });
  addTransportButton(QStringLiteral("playback_previous"),
                     QStringLiteral("Previous frame"), []() {
                       if (auto *playback = ArtifactPlaybackService::instance()) {
                         playback->goToPreviousFrame();
                       }
                     });
  addTransportButton(QStringLiteral("playback_play"),
                     QStringLiteral("Play or pause"), []() {
                       if (auto *playback = ArtifactPlaybackService::instance()) {
                         playback->togglePlayPause();
                       }
                     });
  addTransportButton(QStringLiteral("playback_next"),
                     QStringLiteral("Next frame"), []() {
                       if (auto *playback = ArtifactPlaybackService::instance()) {
                         playback->goToNextFrame();
                       }
                     });
  addTransportButton(QStringLiteral("playback_end"),
                     QStringLiteral("Go to composition end"), []() {
                       if (auto *playback = ArtifactPlaybackService::instance()) {
                         playback->goToEndFrame();
                       }
                     });

  searchBarLayout->addSpacing(Accessibility::scaledSize(10));
  auto *transportDivider = new QWidget(headerWidget);
  transportDivider->setFixedSize(1, Accessibility::scaledSize(24));
  transportDivider->setAutoFillBackground(true);
  QPalette dividerPalette = transportDivider->palette();
  dividerPalette.setColor(QPalette::Window, QColor(62, 67, 72));
  transportDivider->setPalette(dividerPalette);
  searchBarLayout->addWidget(transportDivider);
  searchBarLayout->addSpacing(Accessibility::scaledSize(10));
  auto *switchesMenu = new QMenu(headerWidget);
  switchesMenu->addSection(QStringLiteral("Timeline options"));
  auto *switchesAction = new QWidgetAction(switchesMenu);
  switchesAction->setDefaultWidget(globalSwitches);
  switchesMenu->addAction(switchesAction);
  auto *moreButton = new TimelineToolCallbackButton(headerWidget);
  styleTimelineToolButton(moreButton);
  moreButton->setIcon(QIcon(ArtifactCore::resolveIconPath(
      QStringLiteral("Studio/timeline_actions.svg"))));
  moreButton->setIconSize(QSize(Accessibility::scaledSize(20),
                                Accessibility::scaledSize(20)));
  moreButton->setFixedSize(Accessibility::scaledSize(36),
                           Accessibility::scaledSize(34));
  moreButton->setToolTip(QStringLiteral("Timeline options"));
  moreButton->setAccessibleName(QStringLiteral("Timeline options"));
  auto *multiCompositionAction = switchesMenu->addAction(tr("Multi-Composition Keyframes"));
  moreButton->setCallback([this, switchesMenu, moreButton, multiCompositionAction]() {
    if (switchesMenu->exec(moreButton->mapToGlobal(QPoint(0, moreButton->height())))
        != multiCompositionAction) return;
    auto *service = ArtifactProjectService::instance();
    if (!service || !service->hasProject()) return;

    MultiCompositionKeyframeDialog dialog(this);
    dialog.setWindowTitle(tr("Multi-Composition Keyframes"));
    dialog.resize(720, 500);
    auto *layout = new QVBoxLayout(&dialog);
    auto *timeLabel = new QLabel(&dialog);
    auto *ruler = new TimelineSecondsSlider(&dialog);
    ruler->setAccessibleName(tr("Shared playhead (seconds)"));
    ruler->setTickPosition(QSlider::TicksBelow);
    layout->addWidget(timeLabel);
    layout->addWidget(ruler);
    auto *scene = new QGraphicsScene(&dialog);
    auto *tracks = new MultiCompositionTrackView(scene, &dialog);
    tracks->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    tracks->setDragMode(QGraphicsView::RubberBandDrag);
    tracks->setMinimumHeight(180);
    layout->addWidget(tracks, 2);
    auto *tree = new QTreeWidget(&dialog);
    tree->setHeaderLabels({tr("Composition / Layer / Property"), tr("Time (s)")});
    tree->setColumnWidth(0, 500);
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree->setUniformRowHeights(true);
    layout->addWidget(tree);
    auto *status = new QLabel(&dialog);
    layout->addWidget(status);
    auto *choose = new TimelineToolCallbackButton(&dialog);
    choose->setText(tr("Choose and Reorder Compositions…"));
    layout->addWidget(choose);
    auto *preview = new TimelineToolCallbackButton(&dialog);
    preview->setText(tr("Preview Current Row’s Composition"));
    layout->addWidget(preview);
    auto *move = new TimelineToolCallbackButton(&dialog);
    move->setText(tr("Offset Selected Keys…"));
    layout->addWidget(move);
    auto *undoButton = new TimelineToolCallbackButton(&dialog);
    undoButton->setText(tr("Undo"));
    layout->addWidget(undoButton);
    auto *redoButton = new TimelineToolCallbackButton(&dialog);
    redoButton->setText(tr("Redo"));
    layout->addWidget(redoButton);

    struct RowKey {
      CompositionID compositionId;
      DopeSheetKeyframeRef key;
    };
    QVector<RowKey> rowKeys;
    QStringList availableIds;
    const auto collectCompositions = [&](auto&& self, const ProjectItem* item) -> void {
      if (!item) return;
      if (item->type() == eProjectItemType::Composition) {
        const auto id = static_cast<const CompositionItem*>(item)->compositionId.toString();
        if (!availableIds.contains(id)) availableIds.append(id);
      }
      for (const auto *child : item->children) self(self, child);
    };
    const auto refreshCompositionChoices = [&] {
      availableIds.clear();
      for (const auto *item : service->projectItems()) {
        collectCompositions(collectCompositions, item);
      }
    };
    refreshCompositionChoices();
    QStringList visibleIds = availableIds;
    ArtifactTimelineKeyframeModel model;
    constexpr double ticksPerSecond = 1000.0;
    constexpr double trackOrigin = 192.0;
    double pixelsPerSecond = 100.0;
    double trackBottom = 24.0;
    QGraphicsLineItem *playhead = nullptr;
    ArtifactCompositionWeakPtr scrubComposition;
    double focusFps = 0.0;
    int64_t focusFrames = 0;
    qint64 lastSeek = -1;
    const auto updateTimeLabel = [&](int tick) {
      timeLabel->setText(tr("%1 s / %2 s").arg(
          QString::number(tick / ticksPerSecond, 'f', 3),
          QString::number(ruler->maximum() / ticksPerSecond, 'f', 3)));
      if (playhead) {
        const double x = trackOrigin + (tick / ticksPerSecond) * pixelsPerSecond;
        playhead->setLine(x, 0.0, x, trackBottom);
      }
    };
    const auto updateFocus = [&] {
      const auto focusedComposition = service->currentComposition().lock();
      scrubComposition = focusedComposition;
      lastSeek = -1;
      focusFps = focusedComposition ? focusedComposition->frameRate().framerate() : 0.0;
      focusFrames = focusedComposition ? timelineCompositionFrameCount(focusedComposition, 1) : 0;
      preview->setToolTip(focusedComposition
          ? tr("Previewing %1").arg(focusedComposition->settings().compositionName().toQString())
          : tr("No composition to preview"));
    };
    const auto populate = [&](const QVector<TimelineKeyframeMove>& selection = {}) {
      tracks->cancelInteraction();
      tree->clear();
      rowKeys.clear();
      playhead = nullptr;
      scene->clear();
      trackBottom = 24.0;
      double durationSeconds = 0.0;
      for (const auto& idText : visibleIds) {
        const auto composition = safeCompositionLookup(CompositionID(idText));
        if (!composition) continue;
        const double fps = composition->frameRate().framerate();
        if (std::isfinite(fps) && fps > 0.0) {
          durationSeconds = std::max(durationSeconds,
              timelineCompositionFrameCount(composition, 1) / fps);
        }
      }
      pixelsPerSecond = durationSeconds > 0.0
          ? std::min(100.0, 12000.0 / durationSeconds) : 100.0;
      const double width = std::max(640.0, trackOrigin + durationSeconds * pixelsPerSecond + 24.0);
      const auto textColor = tracks->palette().color(QPalette::Text);
      const auto bandColor = tracks->palette().color(QPalette::AlternateBase);
      const auto accent = tracks->palette().color(QPalette::Highlight);
      QPolygonF keyDiamond;
      keyDiamond << QPointF(0, -5) << QPointF(5, 0)
                 << QPointF(0, 5) << QPointF(-5, 0);
      const double tickStep = std::max(1.0, std::ceil(75.0 / pixelsPerSecond));
      for (int i = 0; i <= 160 && i * tickStep <= durationSeconds; ++i) {
        auto *label = scene->addSimpleText(tr("%1 s").arg(i * tickStep));
        label->setBrush(QBrush(textColor));
        label->setPos(trackOrigin + i * tickStep * pixelsPerSecond, 1.0);
      }
      updateFocus();
      for (const auto& idText : visibleIds) {
          const CompositionID id(idText);
          const auto composition = safeCompositionLookup(id);
          if (!composition) continue;
          const double fps = composition->frameRate().framerate();
          const bool validFps = std::isfinite(fps) && fps > 0.0;
          scene->addRect(0.0, trackBottom, width, 24.0, QPen(Qt::NoPen), QBrush(bandColor));
          auto *sectionLabel = scene->addSimpleText(
              composition->settings().compositionName().toQString());
          sectionLabel->setBrush(QBrush(textColor));
          sectionLabel->setPos(4.0, trackBottom + 2.0);
          trackBottom += 24.0;
          auto *section = new QTreeWidgetItem(tree, {
              composition->settings().compositionName().toQString(),
              tr("%1 fps").arg(composition->frameRate().framerate())});
          section->setData(0, Qt::UserRole + 1, idText);
          section->setExpanded(true);
          for (const auto& layer : composition->allLayerRef()) {
            if (!layer) continue;
            auto *layerLabel = scene->addSimpleText(
                tracks->fontMetrics().elidedText(layer->layerName(), Qt::ElideRight, 170));
            layerLabel->setBrush(QBrush(textColor));
            layerLabel->setPos(16.0, trackBottom + 2.0);
            if (validFps) {
              const double first = layer->inPoint().framePosition() / fps;
              const double span = (static_cast<double>(layer->outPoint().framePosition()) -
                                   layer->inPoint().framePosition()) / fps;
              scene->addRect(trackOrigin + first * pixelsPerSecond, trackBottom + 4.0,
                             std::max(0.0, span * pixelsPerSecond), 14.0,
                             QPen(Qt::NoPen), QBrush(accent));
            }
            auto *layerRow = new QTreeWidgetItem(section, {layer->layerName()});
            layerRow->setFlags(layerRow->flags() & ~Qt::ItemIsSelectable);
            trackBottom += 22.0;
            QHash<QString, double> propertyLanes;
            for (const auto& entry : model.collectDopeSheetKeyframesForLayer(id, layer->id())) {
              const QString propertyLabel =
                  ArtifactTimelineKeyframeModel::displayLabelForPropertyPath(entry.propertyPath);
              const double seconds = validFps
                  ? entry.keyframe.time.rescaledTo(layer->keyframeTimeScale()) / fps
                  : entry.keyframe.time.toSeconds();
              auto *keyRow = new QTreeWidgetItem(layerRow, {
                  propertyLabel, QString::number(seconds, 'f', 3)});
              keyRow->setData(0, Qt::UserRole, static_cast<qlonglong>(rowKeys.size()));
              const bool selected = std::any_of(selection.cbegin(), selection.cend(),
                  [&](const TimelineKeyframeMove& move) {
                    return move.compositionId == id && move.source.layerId == entry.layerId &&
                           move.source.propertyPath == entry.propertyPath &&
                           move.destination == entry.keyframe.time;
                  });
              if (std::isfinite(seconds)) {
                auto lane = propertyLanes.constFind(entry.propertyPath);
                if (lane == propertyLanes.cend()) {
                  propertyLanes.insert(entry.propertyPath, trackBottom);
                  lane = propertyLanes.constFind(entry.propertyPath);
                  auto *label = scene->addSimpleText(tracks->fontMetrics().elidedText(
                      propertyLabel, Qt::ElideRight, 154));
                  label->setBrush(QBrush(textColor));
                  label->setPos(28.0, trackBottom + 1.0);
                  trackBottom += 19.0;
                }
                auto *marker = scene->addPolygon(
                    keyDiamond, QPen(Qt::black), QBrush(QColor(255, 214, 110)));
                marker->setPos(trackOrigin + seconds * pixelsPerSecond, lane.value() + 9.0);
                marker->setFlag(QGraphicsItem::ItemIsSelectable);
                marker->setZValue(3.0);
                marker->setData(0, static_cast<qlonglong>(rowKeys.size()));
                if (selected) marker->setSelected(true);
                marker->setToolTip(keyRow->text(0) + QStringLiteral(" · ") + keyRow->text(1));
              }
              rowKeys.push_back({id, {entry.layerId, entry.propertyPath, entry.keyframe.time}});
            }
            layerRow->setExpanded(true);
          }
      }
      scene->setSceneRect(0.0, 0.0, width, trackBottom);
      playhead = scene->addLine(QLineF(), QPen(textColor));
      playhead->setZValue(2.0);
      const auto onValue = std::exchange(ruler->onValue, {});
      const int lastTick = static_cast<int>(std::clamp(
          std::ceil(durationSeconds * ticksPerSecond), 0.0,
          static_cast<double>(std::numeric_limits<int>::max())));
      ruler->setRange(0, lastTick);
      ruler->setTickInterval(std::max(1000, lastTick / 12));
      updateTimeLabel(ruler->value());
      ruler->onValue = onValue;
      const auto *history = UndoManager::instance();
      undoButton->setEnabled(history && history->canUndo());
      redoButton->setEnabled(history && history->canRedo());
    };
    populate();
    if (std::isfinite(focusFps) && focusFps > 0.0) {
      ruler->setValue(static_cast<int>(std::clamp(
          std::round(currentFrame() / focusFps * ticksPerSecond),
          0.0, static_cast<double>(ruler->maximum()))));
      updateTimeLabel(ruler->value());
    }
    ruler->onValue = [&](int tick) {
      updateTimeLabel(tick);
      if (!std::isfinite(focusFps) || focusFps <= 0.0 || focusFrames <= 0) return;
      const double frame = std::round(tick / ticksPerSecond * focusFps);
      const auto target = static_cast<qint64>(std::clamp(
          frame, 0.0, static_cast<double>(std::min<int64_t>(
              focusFrames - 1, std::numeric_limits<int>::max()))));
      if (auto *app = ArtifactApplicationManager::instance()) {
        if (auto *context = app->activeContextService()) {
          const auto composition = scrubComposition.lock();
          if (composition && context->activeComposition().get() == composition.get() &&
              target != lastSeek) {
            lastSeek = target;
            context->seekToFrame(target);
          }
        }
      }
    };
    choose->setCallback([&] {
      refreshCompositionChoices();
      QDialog picker(&dialog);
      picker.setWindowTitle(tr("Displayed Compositions"));
      auto *pickerLayout = new QVBoxLayout(&picker);
      auto *items = new QListWidget(&picker);
      items->setDragDropMode(QAbstractItemView::InternalMove);
      pickerLayout->addWidget(items);
      QStringList order;
      for (const auto& id : visibleIds) {
        if (availableIds.contains(id)) order.append(id);
      }
      for (const auto& id : availableIds) {
        if (!order.contains(id)) order.append(id);
      }
      for (const auto& id : order) {
        const auto composition = safeCompositionLookup(CompositionID(id));
        if (!composition) continue;
        auto *item = new QListWidgetItem(
            composition->settings().compositionName().toQString(), items);
        item->setData(Qt::UserRole, id);
        item->setCheckState(visibleIds.contains(id) ? Qt::Checked : Qt::Unchecked);
        item->setFlags((item->flags() | Qt::ItemIsDragEnabled) & ~Qt::ItemIsDropEnabled);
      }
      auto *apply = new TimelineToolCallbackButton(&picker);
      apply->setText(tr("Apply"));
      apply->setCallback([&picker] { picker.accept(); });
      pickerLayout->addWidget(apply);
      if (picker.exec() != QDialog::Accepted) return;
      visibleIds.clear();
      for (int i = 0; i < items->count(); ++i) {
        const auto *item = items->item(i);
        if (item->checkState() == Qt::Checked) {
          visibleIds.append(item->data(Qt::UserRole).toString());
        }
      }
      populate();
    });
    preview->setCallback([&] {
      auto *section = tree->currentItem();
      if (!section) return;
      while (section->parent()) section = section->parent();
      const CompositionID id(section->data(0, Qt::UserRole + 1).toString());
      if (!service->changeCurrentComposition(id).success) {
        status->setText(tr("Could not switch the preview composition."));
        return;
      }
      updateFocus();
      status->setText(preview->toolTip());
      // The existing composition switch publishes its change first.
      QTimer::singleShot(0, &dialog, [&] {
        if (ruler->onValue) ruler->onValue(ruler->value());
      });
    });
    const auto moveKeys = [&](const QVector<qsizetype>& indices, double offset) {
      QVector<TimelineKeyframeMove> moves;
      moves.reserve(indices.size());
      for (const auto index : indices) {
        const auto& row = rowKeys.at(index);
        const auto composition = safeCompositionLookup(row.compositionId);
        const auto layer = composition ? composition->layerById(row.key.layerId)
                                       : ArtifactAbstractLayerPtr{};
        if (!layer) {
          populate();
          status->setText(tr("A selected layer is no longer available."));
          return;
        }
        const double fps = composition->frameRate().framerate();
        const double frame = std::round(
            row.key.time.rescaledTo(layer->keyframeTimeScale()) + offset * fps);
        if (!std::isfinite(fps) || fps <= 0.0 || !std::isfinite(frame) || frame < 0.0 ||
            frame >= timelineCompositionFrameCount(composition, 1) ||
            frame > static_cast<double>(std::numeric_limits<int>::max())) {
          status->setText(tr("A destination is outside its composition."));
          return;
        }
        const auto sourceFrame = row.key.time.rescaledTo(layer->keyframeTimeScale());
        moves.push_back({row.compositionId, row.key, frame == sourceFrame
            ? row.key.time : layer->keyframeTimeAtFrame(static_cast<int64_t>(frame))});
      }
      if (model.moveKeyframesTogether(moves)) {
        populate(moves);
        status->setText(tr("Keyframes moved."));
      } else {
        status->setText(tr("Could not move the selection. Check locked layers and overlapping keys."));
      }
    };
    tracks->seek = [&](double x) {
      const double tick = (x - trackOrigin) / pixelsPerSecond * ticksPerSecond;
      ruler->setValue(static_cast<int>(std::clamp(std::round(tick), 0.0,
                                                static_cast<double>(ruler->maximum()))));
    };
    const auto selectedMarkers = [&] {
      QVector<qsizetype> indices;
      for (const auto* item : scene->selectedItems()) {
        if (item->data(0).isValid()) indices.push_back(item->data(0).toLongLong());
      }
      return indices;
    };
    tracks->moveSelected = [&](double pixels) {
      moveKeys(selectedMarkers(), pixels / pixelsPerSecond);
    };
    move->setCallback([&] {
      auto indices = selectedMarkers();
      if (indices.isEmpty()) {
        for (const auto* item : tree->selectedItems()) {
          const auto index = item->data(0, Qt::UserRole);
          if (index.isValid()) indices.push_back(index.toLongLong());
        }
      }
      if (indices.isEmpty()) {
        status->setText(tr("Select keyframes to offset."));
        return;
      }
      bool confirmed = false;
      const double offset = QInputDialog::getDouble(&dialog, tr("Offset Selected Keys"),
          tr("Offset (seconds)"), 0.0, -86400.0, 86400.0, 4, &confirmed);
      if (confirmed && offset != 0.0) moveKeys(indices, offset);
    });
    dialog.stepHistory = [&](bool redo) {
      auto *history = UndoManager::instance();
      if (!history || (redo ? !history->canRedo() : !history->canUndo())) return;
      if (redo) {
        history->redo();
      } else {
        history->undo();
      }
      populate();
    };
    undoButton->setCallback([&] { dialog.stepHistory(false); });
    redoButton->setCallback([&] { dialog.stepHistory(true); });
    dialog.exec();
    dialog.stepHistory = {};
    undoButton->setCallback({});
    redoButton->setCallback({});
    ruler->onValue = {};
    tracks->seek = {};
    tracks->moveSelected = {};
    choose->setCallback({});
    preview->setCallback({});
    move->setCallback({});
  });
  searchBarLayout->addWidget(moreButton);
  searchBarLayout->addWidget(miniKeyEditorButton);

  auto *leftHeaderPriorityFilter = new LeftHeaderPriorityFilter(
      headerWidget, leftHeader, searchBar, moreButton, headerWidget);
  headerWidget->installEventFilter(leftHeaderPriorityFilter);
  leftHeaderPriorityFilter->sync();

  auto leftSubHeaderSpacer = new QWidget();
  leftSubHeaderSpacer->setObjectName(QStringLiteral("timelineLeftSubHeaderSpacer"));
  // Column header + spacer must equal ruler/cache + work area on the right.
  // Keep this independent of the full-width toolbar height.
  leftSubHeaderSpacer->setFixedHeight(
      Accessibility::scaledSize(44 + kTimelineWorkAreaRowHeight) -
      26); // ArtifactLayerPanelHeaderWidget's fixed logical height.
  leftSubHeaderSpacer->setSizePolicy(QSizePolicy::Expanding,
                                     QSizePolicy::Fixed);
  leftSubHeaderSpacer->setAutoFillBackground(true);
  QPalette subHeaderPalette = leftSubHeaderSpacer->palette();
  subHeaderPalette.setColor(QPalette::Window, QColor(35, 39, 43));
  leftSubHeaderSpacer->setPalette(subHeaderPalette);

  auto *curvePropertyPanel = impl_->curvePropertyPanel_ = new QWidget();
  curvePropertyPanel->setObjectName(QStringLiteral("timelineCurvePropertyPanel"));
  auto *curvePropertyLayout = new QVBoxLayout(curvePropertyPanel);
  curvePropertyLayout->setContentsMargins(8, 8, 8, 8);
  curvePropertyLayout->setSpacing(6);
  auto *curvePropertySummary = impl_->curvePropertySummaryLabel_ =
      new QLabel(QStringLiteral("Animated Channels"));
  auto *curvePropertyList = impl_->curvePropertyList_ = new QListWidget();
  curvePropertySummary->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  {
    QFont font = curvePropertySummary->font();
    font.setWeight(QFont::DemiBold);
    curvePropertySummary->setFont(font);
    QPalette pal = curvePropertySummary->palette();
    pal.setColor(QPalette::WindowText, QColor(191, 224, 255));
    curvePropertySummary->setPalette(pal);
  }
  curvePropertyList->setSelectionMode(QAbstractItemView::SingleSelection);
  curvePropertyList->setItemDelegate(new CurveChannelDelegate(curvePropertyList));
  curvePropertyList->setFocusPolicy(Qt::StrongFocus);
  curvePropertyList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  curvePropertyList->setMinimumHeight(108);
  curvePropertyList->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  curvePropertyPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  curvePropertyList->setAlternatingRowColors(false);
  curvePropertyList->setUniformItemSizes(true);
  curvePropertyList->setFrameShape(QFrame::NoFrame);
  curvePropertyList->setSpacing(0);
  {
    QPalette pal = curvePropertyList->palette();
    pal.setColor(QPalette::Base, QColor(27, 29, 31));
    pal.setColor(QPalette::AlternateBase, QColor(25, 28, 31));
    pal.setColor(QPalette::Highlight, QColor(29, 67, 103));
    pal.setColor(QPalette::HighlightedText, QColor(242, 246, 250));
    curvePropertyList->setPalette(pal);
  }
  curvePropertyLayout->addWidget(curvePropertySummary);
  curvePropertyLayout->addWidget(curvePropertyList, 1);
  curvePropertyPanel->setVisible(false);
  QObject::connect(curvePropertyList, &QListWidget::itemClicked, this,
                   [this](QListWidgetItem *item) {
                     if (!impl_ || !impl_->curveEditor_ || !item) {
                       return;
                     }
                     const int trackIndex = item->data(Qt::UserRole).toInt();
                     impl_->focusedCurveTrackIndex_ =
                         (impl_->focusedCurveTrackIndex_ == trackIndex) ? -1 : trackIndex;
      impl_->curveFocusPinned_ =
          impl_->focusedCurveTrackIndex_ >= 0;
      impl_->curveShowAllChannels_ = false;
      impl_->curveEditor_->focusTrack(impl_->focusedCurveTrackIndex_);
                     updateCurvePropertyList();
                     impl_->curveEditor_->setFocus(Qt::MouseFocusReason);
                   });
  QObject::connect(curvePropertyList, &QListWidget::itemDoubleClicked, this,
                   [this](QListWidgetItem *item) {
                     if (!impl_ || !impl_->curveEditor_ || !item) {
                       return;
                     }
                     const int trackIndex = item->data(Qt::UserRole).toInt();
                     if (trackIndex < 0) {
                       impl_->focusedCurveTrackIndex_ = -1;
                     } else {
                       impl_->focusedCurveTrackIndex_ = trackIndex;
                     }
                     impl_->curveFocusPinned_ =
                         impl_->focusedCurveTrackIndex_ >= 0;
                     impl_->curveShowAllChannels_ = false;
                     impl_->curveEditor_->focusTrack(impl_->focusedCurveTrackIndex_);
                     updateCurvePropertyList();
                     impl_->curveEditor_->setFocus(Qt::MouseFocusReason);
                   });

  auto leftLayout = new QVBoxLayout();
  leftLayout->setSpacing(0);
  leftLayout->setContentsMargins(0, 0, 0, 0);
  leftLayout->addWidget(leftTopSpacer);
  // Keep column titles directly below the toolbar, with the time-control
  // allowance below them so the first layer still aligns with the track pane.
  if (auto *tableLayout = qobject_cast<QVBoxLayout *>(layerTreeView->layout())) {
    tableLayout->insertWidget(1, leftSubHeaderSpacer);
  }
  leftLayout->addWidget(leftSplitter, 1);
  leftLayout->addWidget(curvePropertyPanel, 1);
  auto *leftNavigatorSpacer = impl_->leftNavigatorSpacer_ = new QWidget();
  leftNavigatorSpacer->setObjectName(QStringLiteral("timelineLeftNavigatorSpacer"));
  leftNavigatorSpacer->setFixedHeight(Accessibility::scaledSize(kTimelineTopRowHeight));
  leftLayout->addWidget(leftNavigatorSpacer);

  auto leftPanel = impl_->timelineLeftPanel_ = new QWidget();
  leftPanel->setObjectName(QStringLiteral("timelineLeftPanel"));
  leftPanel->setLayout(leftLayout);
  {
    QPalette panelPalette = leftPanel->palette();
    panelPalette.setColor(QPalette::Window, QColor(35, 39, 43));
    leftPanel->setPalette(panelPalette);
    leftPanel->setAutoFillBackground(true);
  }

  auto timeNavigatorWidget = impl_->navigator_ =
      new ArtifactTimelineNavigatorWidget();
  auto workAreaWidget = impl_->workArea_ = new WorkAreaControl();
  auto scrubBar = impl_->scrubBar_ = new ArtifactTimelineScrubBar();

  auto painterTrackView = impl_->painterTrackView_ =
      new ArtifactTimelineTrackPainterView();
  painterTrackView->setProperty("timelineMiniEditorEnabled", false);
  miniKeyEditorButton->setCallback([this, miniKeyEditorButton]() {
    if (!impl_ || !impl_->painterTrackView_) {
      return;
    }
    impl_->painterTrackView_->setProperty(
        "timelineMiniEditorEnabled", miniKeyEditorButton->isChecked());
    impl_->painterTrackView_->update();
    updateKeyframeState();
  });
  workAreaWidget->setProperty("timelineDrawPlayhead", false);
  scrubBar->setProperty("timelineDrawPlayhead", false);
  painterTrackView->setProperty("timelineDrawPlayhead", false);
  auto curveEditor = impl_->curveEditor_ = new ArtifactCurveEditorWidget();
  painterTrackView->setDurationFrames(kDefaultTimelineFrames);
  painterTrackView->setTrackCount(1);
  painterTrackView->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  curveEditor->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  curveEditor->setMinimumHeight(180);
  curveEditor->setHandleEditingEnabled(true);
  impl_->curveHandleEditingEnabled_ = true;
  curveEditor->setVisible(true);
  impl_->curveEditorGraphMode_ = curveEditorGraphModeFromSettings();

  auto *curveHeader = impl_->curveToolbar_ = new QWidget();
  curveHeader->setObjectName(QStringLiteral("timelineCurveHeader"));
  curveHeader->setFixedHeight(Accessibility::scaledSize(42));
  curveHeader->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  for (auto *button : {keyframeAddButton, keyframeRemoveButton,
                       keyframeCopyButton, keyframePasteButton,
                       keyframeEaseCopyButton, keyframeEasePasteButton,
                       keyframeSnippetButton, keyframeEaseInButton,
                       keyframeEaseOutButton, keyframeEaseInOutButton}) {
    button->setParent(curveHeader);
    button->setVisible(false);
  }
  {
    QPalette pal = curveHeader->palette();
    const auto& theme = ArtifactCore::currentDCCTheme();
    pal.setColor(QPalette::Window, QColor(theme.secondaryBackgroundColor).darker(110));
    curveHeader->setPalette(pal);
    curveHeader->setAutoFillBackground(true);
  }
  auto *curveHeaderLayout = new QHBoxLayout(curveHeader);
  curveHeaderLayout->setContentsMargins(10, 6, 10, 6);
  curveHeaderLayout->setSpacing(6);
  impl_->curveEditorSummaryLabel_ = new QLabel(QStringLiteral("カーブエディタ"));
  impl_->curveEditorSummaryLabel_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
  impl_->curveEditorSummaryLabel_->setMaximumWidth(260);
  impl_->curveEditorSummaryLabel_->setTextInteractionFlags(Qt::NoTextInteraction);
  impl_->curveEditorSummaryLabel_->setToolTip(QStringLiteral("選択したキーフレームのカーブ編集ビュー"));
  curveHeaderLayout->addWidget(impl_->curveEditorSummaryLabel_);
  impl_->curveEditorSummaryLabel_->hide();
  curveHeaderLayout->addSpacing(8);
  impl_->curveEditorModeButton_ = new QToolButton(curveHeader);
  impl_->curveEditorModeButton_->setObjectName(QStringLiteral("timelineCurveEditorModeButton"));
  styleTimelineToolButton(impl_->curveEditorModeButton_);
  impl_->curveEditorModeButton_->setCursor(Qt::PointingHandCursor);
  impl_->curveEditorModeButton_->setToolTip(QStringLiteral("Switch between Value and Speed graph modes"));
  QObject::connect(impl_->curveEditorModeButton_, &QToolButton::clicked, this, [this]() {
    if (!impl_) {
      return;
    }
    if (impl_->curveEditorGraphMode_ == CurveEditorGraphMode::Speed) {
      showValueGraph();
    } else {
      showSpeedGraph();
    }
  });
  impl_->curveEditorModeButton_->setText(
      impl_->curveEditorGraphMode_ == CurveEditorGraphMode::Speed
          ? QStringLiteral("Speed")
          : QStringLiteral("Value"));
  impl_->curveEditorFitButton_ = new QToolButton(curveHeader);
  impl_->curveEditorFitButton_->setObjectName(QStringLiteral("timelineCurveEditorFitButton"));
  impl_->curveEditorFitButton_->setText(QStringLiteral("Fit"));
  styleTimelineToolButton(impl_->curveEditorFitButton_);
  impl_->curveEditorFitButton_->setToolTip(QStringLiteral("表示中のカーブに合わせてビューを調整"));
  QObject::connect(impl_->curveEditorFitButton_, &QToolButton::clicked, this, [this]() {
    if (impl_ && impl_->curveEditor_) {
      impl_->curveEditor_->fitToContent();
    }
  });
  impl_->curveEditorValueButton_ = new QToolButton(curveHeader);
  impl_->curveEditorValueButton_->setObjectName(QStringLiteral("timelineCurveEditorValueButton"));
  styleTimelineToolButton(impl_->curveEditorValueButton_);
  impl_->curveEditorValueButton_->setText(QStringLiteral("Value..."));
  impl_->curveEditorValueButton_->setToolTip(
      QStringLiteral("Set the numeric value of selected keyframes"));
  QObject::connect(impl_->curveEditorValueButton_, &QToolButton::clicked, this, [this]() {
    if (impl_ && impl_->curveEditor_) {
      impl_->curveEditor_->promptSetSelectedKeyValue();
    }
  });
  impl_->curveEditorFrameButton_ = new QToolButton(curveHeader);
  styleTimelineToolButton(impl_->curveEditorFrameButton_);
  impl_->curveEditorFrameButton_->setText(QStringLiteral("Frame..."));
  impl_->curveEditorFrameButton_->setToolTip(
      QStringLiteral("Set the frame of the selected keyframe"));
  QObject::connect(impl_->curveEditorFrameButton_, &QToolButton::clicked, this, [this]() {
    if (impl_ && impl_->curveEditor_) {
      impl_->curveEditor_->promptSetSelectedKeyFrame();
    }
  });
  impl_->curveEditorHandleButton_ = new QToolButton(curveHeader);
  impl_->curveEditorHandleButton_->setObjectName(QStringLiteral("timelineCurveEditorHandleButton"));
  styleTimelineToolButton(impl_->curveEditorHandleButton_);
  impl_->curveEditorHandleButton_->setCheckable(true);
  impl_->curveEditorHandleButton_->setChecked(true);
  impl_->curveEditorHandleButton_->setText(QStringLiteral("Handles On"));
  impl_->curveEditorHandleButton_->setToolTip(
      QStringLiteral("Bezier handle editing is enabled for Value graph keyframes"));
  QObject::connect(impl_->curveEditorHandleButton_, &QToolButton::toggled, this,
                   [this](bool enabled) {
                     if (!impl_ || !impl_->curveEditor_) {
                       return;
                     }
                     impl_->curveHandleEditingEnabled_ = enabled;
                     impl_->curveEditor_->setHandleEditingEnabled(enabled);
                     refreshCurveEditorTracks();
                   });
  const auto makeTangentButton =
      [curveHeader](const QString& text, const QString& tooltip) {
        auto *button = new TimelineToolCallbackButton(curveHeader);
        styleTimelineToolButton(button);
        button->setText(text);
        button->setToolTip(tooltip);
        button->setAccessibleName(text);
        button->setAccessibleDescription(tooltip);
        return button;
      };
  auto applyTangentEditWithUndo = [this](const QString& label,
                                         const std::function<bool()>& op) {
    if (!impl_ || !impl_->curveEditor_) {
      return;
    }
    const auto composition = safeCompositionLookup(impl_->compositionId_);
    if (!composition) {
      return;
    }
    const auto beforeSnapshots =
        captureCurveEditorPropertySnapshots(composition, impl_->curveBindings_);
    if (!op()) {
      return;
    }
    writeBackCurveEditorTangentEdits(composition, impl_->curveBindings_,
                                     impl_->curveTracks_, impl_->curveEditor_->tracks());
    const auto afterSnapshots =
        captureCurveEditorPropertySnapshots(composition, impl_->curveBindings_);
    if (!sameCurveEditorSnapshots(beforeSnapshots, afterSnapshots)) {
        if (auto* mgr = UndoManager::instance()) {
          QPointer<ArtifactTimelineWidget> self(this);
          if (!mgr->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
              label,
            TimelineKeyframeSnapshotCommand::Operation{
            [self, composition, afterSnapshots]() {
              const bool applied =
                  applyKeyframePropertySnapshots(composition, afterSnapshots);
              if (self && self->impl_ && self->impl_->curveEditor_) {
                self->refreshCurveEditorTracks();
              }
              return applied;
            }},
            TimelineKeyframeSnapshotCommand::Operation{
            [self, composition, beforeSnapshots]() {
              const bool applied =
                  applyKeyframePropertySnapshots(composition, beforeSnapshots);
              if (self && self->impl_ && self->impl_->curveEditor_) {
                self->refreshCurveEditorTracks();
              }
              return applied;
            }}))) {
            applyKeyframePropertySnapshots(composition, beforeSnapshots);
          }
        }
    }
    refreshCurveEditorTracks();
  };
  impl_->curveEditorAutoTangentButton_ = makeTangentButton(
      QStringLiteral("Auto"), QStringLiteral("Auto tangent for selected FCurve key"));
  static_cast<TimelineToolCallbackButton *>(impl_->curveEditorAutoTangentButton_)
      ->setCallback([this, applyTangentEditWithUndo]() {
        applyTangentEditWithUndo(QStringLiteral("Auto Tangent"), [this]() {
          return impl_ && impl_->curveEditor_ &&
                 impl_->curveEditor_->setSelectedKeyAutoTangents();
        });
      });
  impl_->curveEditorFlatTangentButton_ = makeTangentButton(
      QStringLiteral("Flat"), QStringLiteral("Flat tangent for selected FCurve key"));
  impl_->curveEditorFlatTangentButton_->setVisible(false);
  static_cast<TimelineToolCallbackButton *>(impl_->curveEditorFlatTangentButton_)
      ->setCallback([this, applyTangentEditWithUndo]() {
        applyTangentEditWithUndo(QStringLiteral("Flat Tangent"), [this]() {
          return impl_ && impl_->curveEditor_ &&
                 impl_->curveEditor_->setSelectedKeyFlatTangents();
        });
      });
  impl_->curveEditorLinearTangentButton_ = makeTangentButton(
      QStringLiteral("Linear"), QStringLiteral("Linear tangent for selected FCurve key"));
  static_cast<TimelineToolCallbackButton *>(impl_->curveEditorLinearTangentButton_)
      ->setCallback([this, applyTangentEditWithUndo]() {
        applyTangentEditWithUndo(QStringLiteral("Linear Tangent"), [this]() {
          return impl_ && impl_->curveEditor_ &&
                 impl_->curveEditor_->setSelectedKeyLinearTangents();
        });
      });
  impl_->curveEditorBrokenTangentButton_ = makeTangentButton(
      QStringLiteral("Break"), QStringLiteral("Break incoming and outgoing tangents"));
  static_cast<TimelineToolCallbackButton *>(impl_->curveEditorBrokenTangentButton_)
      ->setCallback([this, applyTangentEditWithUndo]() {
        applyTangentEditWithUndo(QStringLiteral("Break Tangents"), [this]() {
          return impl_ && impl_->curveEditor_ &&
                 impl_->curveEditor_->setSelectedKeyBrokenTangents();
        });
      });
  impl_->curveEditorUnifiedTangentButton_ = makeTangentButton(
      QStringLiteral("Unify"), QStringLiteral("Unify incoming and outgoing tangents"));
  static_cast<TimelineToolCallbackButton *>(impl_->curveEditorUnifiedTangentButton_)
      ->setCallback([this, applyTangentEditWithUndo]() {
        applyTangentEditWithUndo(QStringLiteral("Unify Tangents"), [this]() {
          return impl_ && impl_->curveEditor_ &&
                 impl_->curveEditor_->setSelectedKeyUnifiedTangents();
        });
      });
  impl_->curveEditorConstantButton_ = makeTangentButton(
      QStringLiteral("Step"), QStringLiteral("Use constant interpolation to the next key"));
  static_cast<TimelineToolCallbackButton *>(impl_->curveEditorConstantButton_)
      ->setCallback([this, applyTangentEditWithUndo]() {
        applyTangentEditWithUndo(QStringLiteral("Constant Interpolation"), [this]() {
          return impl_ && impl_->curveEditor_ && impl_->curveEditor_->setSelectedKeyConstant();
        });
      });
  impl_->curveEditorBezierButton_ = makeTangentButton(
      QStringLiteral("Bezier"), QStringLiteral("Use Bezier interpolation to the next key"));
  static_cast<TimelineToolCallbackButton *>(impl_->curveEditorBezierButton_)
      ->setCallback([this, applyTangentEditWithUndo]() {
        applyTangentEditWithUndo(QStringLiteral("Bezier Interpolation"), [this]() {
          return impl_ && impl_->curveEditor_ && impl_->curveEditor_->setSelectedKeyBezier();
        });
      });
  impl_->curveEditorPinButton_ = new QToolButton(curveHeader);
  impl_->curveEditorPinButton_->setObjectName(QStringLiteral("timelineCurveEditorPinButton"));
  styleTimelineToolButton(impl_->curveEditorPinButton_);
  impl_->curveEditorPinButton_->setCheckable(true);
  impl_->curveEditorPinButton_->setChecked(false);
  impl_->curveEditorPinButton_->setText(QStringLiteral("All Channels"));
  impl_->curveEditorPinButton_->setToolTip(
      QStringLiteral("Show all curve tracks in the graph editor"));
  {
    QFont pinFont = impl_->curveEditorPinButton_->font();
    pinFont.setBold(true);
    impl_->curveEditorPinButton_->setFont(pinFont);
  }
  QObject::connect(impl_->curveEditorPinButton_, &QToolButton::toggled, this,
                   [this](bool pinned) {
                     if (!impl_) {
                       return;
                     }
                     impl_->curveFocusPinned_ = pinned;
                     impl_->curveShowAllChannels_ = !pinned;
                     if (impl_->curveShowAllChannels_) {
                       impl_->focusedCurveTrackIndex_ = -1;
                     } else if (impl_->focusedCurveTrackIndex_ < 0) {
                       impl_->graphEditorNeedsFit_ = true;
                     }
                     if (impl_->curveEditor_) {
                       impl_->curveEditor_->focusTrack(impl_->focusedCurveTrackIndex_);
                     }
                     refreshCurveEditorTracks();
                   });
  auto *curveEditorMoreButton = new TimelineToolCallbackButton(curveHeader);
  styleTimelineToolButton(curveEditorMoreButton);
  curveEditorMoreButton->setText(QStringLiteral("More..."));
  curveEditorMoreButton->setToolTip(
      QStringLiteral("Keyframe, easing, snippet, and advanced tangent actions"));
  curveEditorMoreButton->setAccessibleName(QStringLiteral("More curve editor actions"));
  curveEditorMoreButton->setCallback(
      [this, curveEditorMoreButton, keyframeAddButton, keyframeRemoveButton,
       keyframeCopyButton, keyframePasteButton, keyframeEaseCopyButton,
       keyframeEasePasteButton, keyframeSnippetButton, keyframeEaseInButton,
       keyframeEaseOutButton, keyframeEaseInOutButton,
       applyTangentEditWithUndo]() {
        QMenu menu(curveEditorMoreButton);
        QAction *add = menu.addAction(QStringLiteral("Add Keyframe"));
        QAction *remove = menu.addAction(QStringLiteral("Remove Keyframe"));
        menu.addSeparator();
        QAction *copy = menu.addAction(QStringLiteral("Copy Keyframes"));
        QAction *paste = menu.addAction(QStringLiteral("Paste Keyframes"));
        QAction *copyEase = menu.addAction(QStringLiteral("Copy Easing"));
        QAction *pasteEase = menu.addAction(QStringLiteral("Paste Easing"));
        QAction *snippet = menu.addAction(QStringLiteral("Snippets..."));
        QAction *toClip = menu.addAction(QStringLiteral("Convert Selection to Automation Clip"));
        menu.addSeparator();
        QAction *easeIn = menu.addAction(QStringLiteral("Ease In"));
        QAction *easeOut = menu.addAction(QStringLiteral("Ease Out"));
        QAction *easeInOut = menu.addAction(QStringLiteral("Ease In-Out"));
        QAction *flat = menu.addAction(QStringLiteral("Flat Tangents"));
        QAction *chosen = menu.exec(curveEditorMoreButton->mapToGlobal(
            QPoint(0, curveEditorMoreButton->height())));
        if (chosen == add) keyframeAddButton->click();
        else if (chosen == remove) keyframeRemoveButton->click();
        else if (chosen == copy) keyframeCopyButton->click();
        else if (chosen == paste) keyframePasteButton->click();
        else if (chosen == copyEase) keyframeEaseCopyButton->click();
        else if (chosen == pasteEase) keyframeEasePasteButton->click();
        else if (chosen == snippet) keyframeSnippetButton->click();
        else if (chosen == toClip) convertSelectedKeyframesToAutomationClip();
        else if (chosen == easeIn) keyframeEaseInButton->click();
        else if (chosen == easeOut) keyframeEaseOutButton->click();
        else if (chosen == easeInOut) keyframeEaseInOutButton->click();
        else if (chosen == flat)
          applyTangentEditWithUndo(QStringLiteral("Flat Tangent"), [this]() {
            return impl_ && impl_->curveEditor_ &&
                   impl_->curveEditor_->setSelectedKeyFlatTangents();
          });
      });

  const auto addCurveHeaderSeparator = [curveHeader, curveHeaderLayout]() {
    auto *separator = new QFrame(curveHeader);
    separator->setFrameShape(QFrame::VLine);
    separator->setFrameShadow(QFrame::Plain);
    separator->setFixedSize(1, Accessibility::scaledSize(24));
    QPalette palette = separator->palette();
    palette.setColor(QPalette::WindowText, QColor(72, 77, 82));
    separator->setPalette(palette);
    curveHeaderLayout->addWidget(separator);
  };
  curveHeaderLayout->addWidget(impl_->curveEditorModeButton_);
  curveHeaderLayout->addWidget(impl_->curveEditorFitButton_);
  curveHeaderLayout->addWidget(impl_->curveEditorPinButton_);
  addCurveHeaderSeparator();
  curveHeaderLayout->addWidget(impl_->curveEditorHandleButton_);
  curveHeaderLayout->addWidget(impl_->curveEditorAutoTangentButton_);
  curveHeaderLayout->addWidget(impl_->curveEditorLinearTangentButton_);
  curveHeaderLayout->addWidget(impl_->curveEditorBrokenTangentButton_);
  curveHeaderLayout->addWidget(impl_->curveEditorUnifiedTangentButton_);
  curveHeaderLayout->addWidget(impl_->curveEditorConstantButton_);
  curveHeaderLayout->addWidget(impl_->curveEditorBezierButton_);
  addCurveHeaderSeparator();
  curveHeaderLayout->addWidget(curveEditorMoreButton);
  curveHeaderLayout->addStretch(1);

  auto *curveFooter = new QWidget();
  curveFooter->setObjectName(QStringLiteral("timelineCurveKeyEditorFooter"));
  curveFooter->setFixedHeight(Accessibility::scaledSize(48));
  curveFooter->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  {
    QPalette palette = curveFooter->palette();
    palette.setColor(QPalette::Window, QColor(24, 27, 30));
    palette.setColor(QPalette::WindowText, QColor(207, 213, 219));
    curveFooter->setPalette(palette);
    curveFooter->setAutoFillBackground(true);
  }
  auto *curveFooterLayout = new QHBoxLayout(curveFooter);
  curveFooterLayout->setContentsMargins(14, 7, 14, 7);
  curveFooterLayout->setSpacing(8);
  auto *curveKeyLabel = new QLabel(QStringLiteral("Key"), curveFooter);
  QFont curveKeyFont = curveKeyLabel->font();
  curveKeyFont.setWeight(QFont::DemiBold);
  curveKeyLabel->setFont(curveKeyFont);
  curveFooterLayout->addWidget(curveKeyLabel);
  curveFooterLayout->addSpacing(8);
  curveFooterLayout->addWidget(impl_->curveEditorFrameButton_);
  curveFooterLayout->addWidget(impl_->curveEditorValueButton_);
  curveFooterLayout->addSpacing(12);
  auto *curveEditHint = impl_->curveKeyEditHint_ = new QLabel(
      QStringLiteral("Select a key to edit frame and value"), curveFooter);
  QPalette hintPalette = curveEditHint->palette();
  hintPalette.setColor(QPalette::WindowText, QColor(132, 142, 151));
  curveEditHint->setPalette(hintPalette);
  curveFooterLayout->addWidget(curveEditHint);
  curveFooterLayout->addStretch(1);

  timeNavigatorWidget->setTotalFrames(kDefaultTimelineFrames);
  timeNavigatorWidget->setFixedHeight(Accessibility::scaledSize(kTimelineTopRowHeight));
  timeNavigatorWidget->setSizePolicy(QSizePolicy::Expanding,
                                     QSizePolicy::Fixed);
  scrubBar->setFixedHeight(Accessibility::scaledSize(44));
  scrubBar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  workAreaWidget->setFixedHeight(Accessibility::scaledSize(kTimelineWorkAreaRowHeight));
  workAreaWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  scrubBar->setTotalFrames(kDefaultTimelineFrames);
  scrubBar->setCurrentFrame(FramePosition(0));
  scrubBar->setInteractiveSeekingEnabled(false);
  scrubBar->setToolTip(QStringLiteral("RAM preview cache"));
  scrubBar->setVisible(true);
  scrubBar->update();

  if (auto *playback = ArtifactPlaybackService::instance()) {
    const auto visuals = buildTimelineCacheVisuals(playback);
    scrubBar->setFrameStateBitmaps(visuals.readyFrames, visuals.failedFrames,
                                   visuals.onDiskFrames);
    scrubBar->setCachedFrameRange(static_cast<int>(playback->ramPreviewRange().start()),
                                  static_cast<int>(playback->ramPreviewRange().end()),
                                  playback->isRamPreviewEnabled());
  } else {
    scrubBar->setCachedFrameRange(0, 0, false);
  }

  auto updateZoom = [this]() { syncTimelineViewportFromNavigator(); };
  // 幅変化ではズームを確定し直さず、スクロール範囲とルーラーだけ追従させる。
  auto updateViewportAfterResize = [this]() { syncTimelineViewportAfterResize(); };

  auto syncPainterSelectionState = [this](bool forceRefresh = false) {
    this->syncPainterSelectionState(forceRefresh);
    updateKeyframeState();
  };

  syncWorkAreaFromCurrentComposition();

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineNavigatorRangeChangedEvent>(
          [updateZoom](const TimelineNavigatorRangeChangedEvent&) {
            updateZoom();
          }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineWorkAreaChangeRequestedEvent>(
          [this](const TimelineWorkAreaChangeRequestedEvent &event) {
        const auto comp = safeCompositionLookup(impl_->compositionId_);
        if (!comp) {
          return;
        }
        const int64_t totalFrames =
            std::max<int64_t>(1, comp->frameRange().duration());
        const int64_t startFrame = std::clamp<int64_t>(
            static_cast<int64_t>(std::llround(event.start * totalFrames)),
            0, totalFrames);
        const int64_t endFrame = std::clamp<int64_t>(
            static_cast<int64_t>(std::llround(event.end * totalFrames)),
            startFrame, totalFrames);
        if (auto *playback = ArtifactPlaybackService::instance()) {
          (void)playback->setWorkAreaRange(
              comp, FrameRange(startFrame,
                               std::max<int64_t>(startFrame + 1, endFrame)));
        } else {
          comp->setWorkAreaRange(FrameRange(
              startFrame, std::max<int64_t>(startFrame + 1, endFrame)));
        }
      }));
  auto applyTimelineSeek = [this, scrubBar, painterTrackView](double frame) {
    if (!impl_ || !painterTrackView || !scrubBar) {
      return;
    }
    const double maxFrame =
        std::max(0.0, painterTrackView->durationFrames() - 1.0);
    const double clamped = std::clamp(frame, 0.0, maxFrame);
    const int clampedFrame =
        std::clamp(static_cast<int>(std::llround(clamped)), 0,
                   std::max(0, scrubBar->totalFrames() - 1));

    setCurrentFrameForAll(clamped);
    syncPlayheadOverlay();

    // Pointer movement is sub-frame, while composition evaluation is frame
    // based. Keep the visual playhead smooth but do not repeat the expensive
    // seek/cache/property/render path inside the same integer frame.
    if (impl_->lastInteractiveSeekFrame_ == clampedFrame) {
      return;
    }
    impl_->lastInteractiveSeekFrame_ = clampedFrame;

    if (auto *app = ArtifactApplicationManager::instance()) {
      if (auto *ctx = app->activeContextService()) {
        ctx->seekToFrame(clampedFrame);
      }
    }
    auto *playback = ArtifactPlaybackService::instance();
    const auto composition = safeCompositionLookup(impl_->compositionId_);
    if (playback && composition && composition->hasAudio() &&
        !playback->isPlaying()) {
      if (!impl_->audioPreviewActive_) {
        impl_->audioPreviewActive_ = true;
        impl_->audioPreviewFrame_ = clampedFrame;
        playback->playFromFrame(FramePosition(clampedFrame));
      } else {
        impl_->audioPreviewFrame_ = clampedFrame;
        playback->goToFrame(FramePosition(clampedFrame));
      }
      if (impl_->audioPreviewStopTimer_) {
        impl_->audioPreviewStopTimer_->start(220);
      }
    }
  };

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineSeekRequestedEvent>(
          [applyTimelineSeek](const TimelineSeekRequestedEvent &event) {
            applyTimelineSeek(event.frame);
          }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineScrubStartedEvent>([this](const TimelineScrubStartedEvent&) {
        if (!impl_) {
          return;
        }
        impl_->audioPreviewActive_ = false;
        if (impl_->audioPreviewStopTimer_) {
          impl_->audioPreviewStopTimer_->stop();
        }
        ArtifactAudioScrubController::instance().startScrub();
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineSeekRequestedEvent>(
          [](const TimelineSeekRequestedEvent& event) {
            auto& ctrl = ArtifactAudioScrubController::instance();
            if (ctrl.isScrubbing()) {
              ctrl.updateScrubPosition(FramePosition(static_cast<int64_t>(std::llround(event.frame))));
            }
          }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineScrubFinishedEvent>([this](const TimelineScrubFinishedEvent&) {
        if (!impl_) {
          return;
        }
        ArtifactAudioScrubController::instance().stopScrub();
        if (impl_->gpuTimelinePreviewEnabled_) {
          // Immediately flush the final settle frame so the playhead is exact
          buildGpuTimelineSnapshot();
        }
        auto *playback = ArtifactPlaybackService::instance();
        if (!playback || playback->isPlaying()) {
          return;
        }
        const auto composition = safeCompositionLookup(impl_->compositionId_);
        if (!composition || !composition->hasAudio() || !impl_->scrubBar_) {
          return;
        }

        const int previewFrame = std::clamp<int>(
            static_cast<int>(impl_->scrubBar_->currentFrame().framePosition()),
            0,
            std::max<int>(0, impl_->scrubBar_->totalFrames() - 1));
        const int currentFrame = playback->currentFrame().framePosition();
        if (previewFrame == currentFrame) {
          return;
        }

        impl_->audioPreviewActive_ = true;
        impl_->audioPreviewFrame_ = previewFrame;
        playback->playFromFrame(FramePosition(previewFrame));
        if (impl_->audioPreviewStopTimer_) {
          impl_->audioPreviewStopTimer_->start(350);
        }
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineLayerSelectionRequestedEvent>(
      [this](const TimelineLayerSelectionRequestedEvent &event) {
        if (impl_->syncingLayerSelection_) {
          return;
        }
        if (auto composition = safeCompositionLookup(impl_->compositionId_)) {
          if (composition->timelineTransitionById(event.clipId)) {
            impl_->selectedTimelineTransitionId_ = event.clipId;
            refreshTracks();
            return;
          }
        }
        impl_->selectedTimelineTransitionId_.clear();
        if (auto* svc = ArtifactProjectService::instance()) {
          svc->selectLayer(LayerID(event.layerId));
        }
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineClipMoveRequestedEvent>(
      [this](const TimelineClipMoveRequestedEvent &event) {
        if (auto comp = safeCompositionLookup(impl_->compositionId_)) {
          if (const auto transition = comp->timelineTransitionById(event.clipId)) {
            const qint64 start = static_cast<qint64>(std::llround(event.startFrame));
            const qint64 duration = std::max<qint64>(1, transition->range.duration());
            comp->setTimelineTransitionRange(
                transition->id,
                FrameRange(FramePosition(start), FramePosition(start + duration)));
            return;
          }
          if (comp->isGroupContainerNode(event.clipId)) {
            const auto childIds =
                comp->groupContainerChildLayerIds(event.clipId);
            if (childIds.isEmpty()) {
              return;
            }
            qint64 groupStart = std::numeric_limits<qint64>::max();
            QVector<ArtifactAbstractLayerPtr> children;
            children.reserve(childIds.size());
            for (const LayerID& childId : childIds) {
              const auto child = comp->layerById(childId);
              if (!child || child->isTimingLocked()) {
                return;
              }
              groupStart = std::min(
                  groupStart, child->inPoint().framePosition());
              children.push_back(child);
            }
            if (groupStart == std::numeric_limits<qint64>::max()) {
              return;
            }
            const qint64 targetStart =
                std::max<qint64>(
                    0, static_cast<qint64>(std::llround(event.startFrame)));
            const qint64 frameDelta = targetStart - groupStart;
            if (frameDelta == 0) {
              return;
            }
            auto macro = std::make_unique<MacroUndoCommand>(
                QStringLiteral("Move Group Container"));
            for (const auto& child : children) {
              macro->addChild(std::make_unique<MoveLayerToFrameCommand>(
                  impl_->compositionId_, child->id(),
                  child->inPoint().framePosition() + frameDelta,
                  captureTimelineLayerStateSnapshots(comp, {child})));
            }
            if (auto *mgr = UndoManager::instance()) {
              mgr->push(std::move(macro));
            } else {
              macro->redo();
            }
            return;
          }
          const auto layer = comp->layerById(LayerID(event.clipId));
          if (!layer || layer->isTimingLocked()) return;
          const QVector<ArtifactAbstractLayerPtr> layers{layer};
          const auto beforeSnapshots =
              captureTimelineLayerStateSnapshots(comp, layers);
          auto cmd = std::make_unique<MoveLayerToFrameCommand>(
              impl_->compositionId_, layer->id(),
              static_cast<qint64>(std::llround(event.startFrame)),
              std::move(beforeSnapshots));
          if (auto *mgr = UndoManager::instance()) {
            mgr->push(std::move(cmd));
          } else {
            cmd->redo();
          }
        }
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineClipSlideRequestedEvent>(
      [this](const TimelineClipSlideRequestedEvent &event) {
        auto comp = safeCompositionLookup(impl_->compositionId_);
        if (!comp) return;
        if (const auto transition = comp->timelineTransitionById(event.clipId)) {
          const qint64 start = static_cast<qint64>(std::llround(event.startFrame));
          const qint64 duration = std::max<qint64>(1, transition->range.duration());
          comp->setTimelineTransitionRange(
              transition->id,
              FrameRange(FramePosition(start), FramePosition(start + duration)));
          return;
        }
        const auto layer = comp->layerById(LayerID(event.clipId));
        if (!layer || layer->isTimingLocked()) return;
        const QVector<ArtifactAbstractLayerPtr> layers{layer};
        const auto beforeSnapshots = captureTimelineLayerStateSnapshots(comp, layers);
        auto cmd = std::make_unique<SlideClipCommand>(
            impl_->compositionId_, LayerID(event.clipId),
            static_cast<qint64>(std::llround(event.startFrame)),
            std::move(beforeSnapshots));
        bool applied = false;
        if (auto *mgr = UndoManager::instance()) {
          applied = mgr->push(std::move(cmd));
        } else {
          cmd->redo();
          applied = cmd->lastOperationSucceeded();
        }
        if (!applied) return;
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineClipResizeRequestedEvent>(
      [this](const TimelineClipResizeRequestedEvent &event) {
        if (auto comp = safeCompositionLookup(impl_->compositionId_)) {
          if (const auto transition = comp->timelineTransitionById(event.clipId)) {
            const qint64 start = static_cast<qint64>(std::llround(event.startFrame));
            const qint64 duration = std::max<qint64>(1, static_cast<qint64>(
                std::llround(event.durationFrame)));
            comp->setTimelineTransitionRange(
                transition->id,
                FrameRange(FramePosition(start), FramePosition(start + duration)));
            return;
          }
          const auto layer = comp->layerById(LayerID(event.clipId));
          if (!layer || layer->isTimingLocked()) return;
          const QVector<ArtifactAbstractLayerPtr> layers{layer};
          const auto beforeSnapshots =
              captureTimelineLayerStateSnapshots(comp, layers);
          auto cmd = std::make_unique<TrimLayerToFrameCommand>(
              impl_->compositionId_, layer->id(),
              static_cast<qint64>(std::llround(event.startFrame)),
              std::max<qint64>(1, static_cast<qint64>(
                  std::llround(event.durationFrame))),
              std::move(beforeSnapshots));
          if (auto *mgr = UndoManager::instance()) {
            mgr->push(std::move(cmd));
          } else {
            cmd->redo();
          }
        }
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineKeyframeMoveRequestedEvent>(
      [this](const TimelineKeyframeMoveRequestedEvent &event) {
        const LayerID layerId(event.layerId);
        const QString &propertyPath = event.propertyPath;
        const qint64 fromFrame = event.fromFrame;
        const qint64 toFrame = event.toFrame;
        const auto schedulePostMoveRefresh = [this]() {
          if (!impl_->pendingKeyframeMoveRefresh_) {
            impl_->pendingKeyframeMoveRefresh_ = true;
            QMetaObject::invokeMethod(
                this,
                [this]() {
                  if (!impl_) {
                    return;
                  }
                  impl_->pendingKeyframeMoveRefresh_ = false;
                  if (!impl_->painterTrackView_) {
                    return;
                  }
                  refreshTracks();
                  updateKeyframeState();
                  updateSelectionState();
              },
              Qt::QueuedConnection);
          }
        };
        const auto composition = safeCompositionLookup(impl_->compositionId_);
        if (!composition || layerId.isNil() || propertyPath.trimmed().isEmpty()) {
          schedulePostMoveRefresh();
          timelineDebugMessage(
              QStringLiteral("Failed to move keyframe for invalid timeline target"));
          return;
        }
        const auto layer = composition->layerById(layerId);
        if (!layer) {
          schedulePostMoveRefresh();
          timelineDebugMessage(
              QStringLiteral("Failed to move keyframe because the layer was not found"));
          return;
        }
        const QString safePropertyPath =
            propertyPath.isNull() ? QStringLiteral("<null>") : propertyPath;
        const QVector<KeyframePropertyRef> refs{{layerId, propertyPath}};
        const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
        const QSet<QString> beforeSelectionKeys{
            keyframeSelectionKey(layerId, propertyPath, fromFrame)};
        const QSet<QString> afterSelectionKeys{
            keyframeSelectionKey(layerId, propertyPath, toFrame)};
        bool mergedExistingKeyframe = false;
        if (moveTimelineKeyframe(composition, layer, propertyPath, fromFrame,
                                 toFrame, &mergedExistingKeyframe)) {
          const auto afterSnapshots =
              captureKeyframePropertySnapshots(composition, refs);
          bool undoAccepted = true;
          if (auto* mgr = UndoManager::instance()) {
            QPointer<ArtifactTimelineWidget> self(this);
            const QString safeFrom = QString::number(fromFrame);
            const QString safeTo = QString::number(toFrame);
            undoAccepted = mgr->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
                QStringLiteral("Move Keyframe"),
                TimelineKeyframeSnapshotCommand::Operation{
                [self, composition, afterSnapshots, afterSelectionKeys]() {
                  const bool applied =
                      applyKeyframePropertySnapshots(composition, afterSnapshots);
                  if (!self) {
                    return applied;
                  }
                  self->refreshTracks();
                  if (self->impl_ && self->impl_->painterTrackView_) {
                    self->impl_->painterTrackView_->setSelectedKeyframeKeys(
                        afterSelectionKeys);
                  }
                  self->updateKeyframeState();
                  self->updateSelectionState();
                  return applied;
                }},
                TimelineKeyframeSnapshotCommand::Operation{
                [self, composition, beforeSnapshots, beforeSelectionKeys]() {
                  const bool applied =
                      applyKeyframePropertySnapshots(composition, beforeSnapshots);
                  if (!self) {
                    return applied;
                  }
                  self->refreshTracks();
                  if (self->impl_ && self->impl_->painterTrackView_) {
                    self->impl_->painterTrackView_->setSelectedKeyframeKeys(
                        beforeSelectionKeys);
                  }
                  self->updateKeyframeState();
                  self->updateSelectionState();
                  return applied;
                }}));
            if (!undoAccepted) {
              applyKeyframePropertySnapshots(composition, beforeSnapshots);
            }
          }
          if (!undoAccepted) {
            schedulePostMoveRefresh();
            timelineDebugMessage(
                QStringLiteral("Failed to move keyframe ") +
                QString::number(fromFrame) + QStringLiteral(" -> ") +
                QString::number(toFrame) +
                QStringLiteral(" for ") + safePropertyPath);
            return;
          }
          const QString mergeNote = mergedExistingKeyframe
                                        ? QStringLiteral(" (merged existing keyframe at destination)")
                                        : QString();
          timelineDebugMessage(
              QStringLiteral("Moved keyframe ") + QString::number(fromFrame) +
              QStringLiteral(" -> ") + QString::number(toFrame) +
              QStringLiteral(" for ") + safePropertyPath + mergeNote);
        } else {
          schedulePostMoveRefresh();
          timelineDebugMessage(
              QStringLiteral("Failed to move keyframe ") +
              QString::number(fromFrame) + QStringLiteral(" -> ") +
              QString::number(toFrame) + QStringLiteral(" for ") +
              safePropertyPath);
        }
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineKeyframeSelectionChangedEvent>(
      [this](const TimelineKeyframeSelectionChangedEvent &) {
        updateKeyframeState();
        updateSelectionState();
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelinePropertyFocusChangedEvent>(
      [this, painterTrackView](const TimelinePropertyFocusChangedEvent &event) {
        if (!impl_ ||
            (!event.compositionId.isEmpty() &&
             event.compositionId != impl_->compositionId_.toString())) {
          return;
        }
        if (painterTrackView) {
          painterTrackView->setKeyframeContext(LayerID(event.layerId),
                                               event.propertyPath);
        }
        updateSelectionState();
      }));
  painterTrackView->setKeyframeContext(layerTreeView->selectedLayerId(),
                                       layerTreeView->currentPropertyPath());
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineZoomLevelChangedEvent>(
      [this](const TimelineZoomLevelChangedEvent &event) {
        if (!impl_ || !impl_->painterTrackView_) {
          return;
        }

        const double duration = std::max(1.0, impl_->painterTrackView_->durationFrames());
        const double zoom = std::max(0.001, impl_->painterTrackView_->pixelsPerFrame());
        const double offset = std::max(0.0, impl_->painterTrackView_->horizontalOffset());
        const int viewW = std::max(1, impl_->painterTrackView_->width());

        if (impl_->scrubBar_) {
          impl_->scrubBar_->setRulerPixelsPerFrame(zoom);
          impl_->scrubBar_->setRulerHorizontalOffset(offset);
        }
        if (impl_->workArea_) {
          impl_->workArea_->setRulerPixelsPerFrame(zoom);
          impl_->workArea_->setRulerHorizontalOffset(offset);
        }

        if (impl_->navigator_ && !impl_->syncingNavigatorViewport_) {
          const double visibleStart = offset / (duration * zoom);
          const double visibleEnd = (offset + static_cast<double>(viewW)) / (duration * zoom);
          const QSignalBlocker blocker(impl_->navigator_);
          impl_->navigator_->setStart(static_cast<float>(std::clamp(visibleStart, 0.0, 1.0)));
          impl_->navigator_->setEnd(static_cast<float>(
              std::clamp(std::max(visibleStart, visibleEnd), 0.0, 1.0)));
        }

        if (impl_->zoomSummaryLabel_) {
          impl_->zoomSummaryLabel_->setText(
              QStringLiteral("Zoom: %1%")
                  .arg(QString::number(std::clamp(event.zoomPercent, 1.0, 6400.0), 'f', 0)));
        }
        if (impl_->timelineLabel_) {
          const double visibleRange = impl_->navigator_
              ? std::max(0.01, static_cast<double>(
                    impl_->navigator_->endValue() - impl_->navigator_->startValue()))
              : 1.0;
          impl_->timelineLabel_->setZoomPercent(100.0 / visibleRange);
        }

        syncPlayheadOverlay();
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineTrackRowHeightChangedEvent>(
      [this](const TimelineTrackRowHeightChangedEvent &event) {
        if (!impl_ || !impl_->layerTimelinePanel_) {
          return;
        }
        impl_->layerTimelinePanel_->setRowHeight(std::max(16, event.rowHeight));
      }));
  if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
    globalSwitches->setShyActive(settings->timelineShyActive());
    globalSwitches->setGraphEditorActive(settings->timelineGraphEditorActive());
  }
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<CurveEditorInteractionStartedEvent>(
      [this](const CurveEditorInteractionStartedEvent &) {
                     if (!impl_) {
                       return;
                     }
                     impl_->curveEditorDragging_ = true;
                     impl_->curveEditorUndoPending_ = false;
                     impl_->curveEditorUndoBeforeSnapshots_.clear();
                     impl_->curveEditorUndoBeforeSelectionKeys_.clear();
                     const auto composition = safeCompositionLookup(impl_->compositionId_);
                     if (composition) {
                       impl_->curveEditorUndoBeforeSnapshots_ =
                           captureCurveEditorPropertySnapshots(
                               composition, impl_->curveBindings_);
                       if (impl_->painterTrackView_) {
                         impl_->curveEditorUndoBeforeSelectionKeys_ =
                             keyframeSelectionKeysFromMarkers(
                                 impl_->painterTrackView_->selectedKeyframeMarkers());
                       }
                       impl_->curveEditorUndoPending_ = true;
                     }
                     if (impl_->curveEditorRefreshTimer_) {
                       impl_->curveEditorRefreshTimer_->stop();
                     }
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<CurveEditorKeySelectedEvent>(
      [this](const CurveEditorKeySelectedEvent &event) {
                     if (!impl_ || !impl_->curvePropertyList_) {
                       return;
                     }
                     impl_->focusedCurveTrackIndex_ = event.trackIndex;
                     impl_->curveFocusPinned_ =
                         impl_->focusedCurveTrackIndex_ >= 0;
                     impl_->curveShowAllChannels_ = false;
                     updateCurvePropertyList();
                     if (event.trackIndex >= 0 &&
                         event.trackIndex < impl_->curvePropertyList_->count()) {
                       if (auto *item = impl_->curvePropertyList_->item(event.trackIndex)) {
                         impl_->curvePropertyList_->scrollToItem(item);
                       }
                     }
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<CurveEditorInteractionFinishedEvent>(
      [this](const CurveEditorInteractionFinishedEvent &) {
                     if (!impl_) {
                       return;
                     }
                     impl_->curveEditorDragging_ = false;
                     const auto composition = safeCompositionLookup(impl_->compositionId_);
                     const auto beforeSnapshots = impl_->curveEditorUndoBeforeSnapshots_;
                     const auto beforeSelectionKeys = impl_->curveEditorUndoBeforeSelectionKeys_;
                      bool finalizedEdit = false;
                     if (composition && impl_->curveEditorUndoPending_) {
                       // CE-1: persist widget-local tangent/handle edits so the
                       // after snapshot covers them in the same undo command.
                       // CE-14: the Speed graph holds derived numbers, so its
                       // widget tracks must never be written back verbatim —
                       // applyCurveEditorSpeedMove already wrote the source
                       // values during the drag.
                       if (impl_->curveEditor_ &&
                           impl_->curveEditorGraphMode_ !=
                               CurveEditorGraphMode::Speed) {
                         writeBackCurveEditorStructureDiffs(
                             composition, impl_->curveBindings_, impl_->curveTracks_,
                             impl_->curveEditor_->tracks());
                         writeBackCurveEditorTangentEdits(
                             composition, impl_->curveBindings_, impl_->curveTracks_,
                             impl_->curveEditor_->tracks());
                       }
                       const auto afterSnapshots = captureCurveEditorPropertySnapshots(
                           composition, impl_->curveBindings_);
                       if (!sameCurveEditorSnapshots(beforeSnapshots, afterSnapshots)) {
                         if (auto *mgr = UndoManager::instance()) {
                           QPointer<ArtifactTimelineWidget> self(this);
                           const auto trackRows = impl_->trackRows_;
                            const bool accepted = mgr->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
                                QStringLiteral("Edit Curve Keyframes"),
                               TimelineKeyframeSnapshotCommand::Operation{
                               [self, composition, afterSnapshots, beforeSelectionKeys, trackRows]() {
                                 const bool applied =
                                     applyKeyframePropertySnapshots(composition, afterSnapshots);
                                 if (!self) {
                                   return applied;
                                 }
                                 ArtifactLayerSelectionManager *selectionManager = nullptr;
                                 if (auto *app = ArtifactApplicationManager::instance()) {
                                   selectionManager = app->layerSelectionManager();
                                 }
                                 if (self->impl_ && self->impl_->painterTrackView_) {
                                   self->impl_->painterTrackView_->syncSelectionState(
                                       composition, selectionManager, trackRows, true);
                                 }
                                 if (self->impl_ && self->impl_->curveEditor_) {
                                   self->refreshCurveEditorTracks();
                                 }
                                 if (self->impl_ && self->impl_->painterTrackView_) {
                                   self->impl_->painterTrackView_->setSelectedKeyframeKeys(
                                       beforeSelectionKeys);
                                 }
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
                                 if (self->impl_ && self->impl_->painterTrackView_) {
                                   self->impl_->painterTrackView_->syncSelectionState(
                                       composition, selectionManager, trackRows, true);
                                 }
                                 if (self->impl_ && self->impl_->curveEditor_) {
                                   self->refreshCurveEditorTracks();
                                 }
                                 if (self->impl_ && self->impl_->painterTrackView_) {
                                   self->impl_->painterTrackView_->setSelectedKeyframeKeys(
                                       beforeSelectionKeys);
                                 }
                                 return applied;
                                }}));
                            if (!accepted) {
                              applyKeyframePropertySnapshots(composition, beforeSnapshots);
                              if (impl_->painterTrackView_) {
                                impl_->painterTrackView_->setSelectedKeyframeKeys(
                                    beforeSelectionKeys);
                              }
                            }
                            finalizedEdit = true;
                          }
                       }
                     }
                     refreshCurveEditorTracks();
                      if (finalizedEdit) {
                        impl_->curveEditorUndoPending_ = false;
                     }
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<CurveEditorKeyMovedEvent>(
      [this](const CurveEditorKeyMovedEvent &event) {
                     const int trackIndex = event.trackIndex;
                     const int keyIndex = event.keyIndex;
                     const int64_t newFrame = event.newFrame;
                     const float newValue = event.newValue;
                     if (!impl_ || trackIndex < 0 ||
                         trackIndex >= static_cast<int>(impl_->curveBindings_.size()) ||
                         trackIndex >= static_cast<int>(impl_->curveTracks_.size())) {
                       return;
                     }

                     const auto composition = safeCompositionLookup(impl_->compositionId_);
                     if (!composition) {
                       return;
                     }

                     const auto& binding = impl_->curveBindings_[trackIndex];
                     const auto& track = impl_->curveTracks_[trackIndex];
                     // CE-14: in Speed mode the dragged number is a speed, so
                     // solve the source value instead of writing it verbatim.
                     const bool speedMode =
                         impl_->curveEditorGraphMode_ == CurveEditorGraphMode::Speed;
                     const bool applied = speedMode
                         ? applyCurveEditorSpeedMove(composition, binding, track,
                                                     keyIndex, newFrame, newValue)
                         : applyCurveEditorMove(composition, binding, track, keyIndex,
                                                newFrame, newValue);
                     if (!applied) {
                       return;
                     }

                     auto& cachedTrack = impl_->curveTracks_[trackIndex];
                     if (keyIndex >= 0 && keyIndex < static_cast<int>(cachedTrack.keys.size())) {
                       cachedTrack.keys[keyIndex].frame = newFrame;
                       cachedTrack.keys[keyIndex].value = newValue;
                     }
                     if (impl_->curveEditorRefreshTimer_) {
                       impl_->curveEditorRefreshTimer_->start(180);
                     }
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<CurveEditorKeyDeletedEvent>(
      [this](const CurveEditorKeyDeletedEvent &event) {
                     const int trackIndex = event.trackIndex;
                     const int keyIndex = event.keyIndex;
                     if (!impl_ || trackIndex < 0 ||
                         trackIndex >= static_cast<int>(impl_->curveBindings_.size()) ||
                         trackIndex >= static_cast<int>(impl_->curveTracks_.size())) {
                       return;
                     }

                     const auto composition = safeCompositionLookup(impl_->compositionId_);
                     if (!composition) {
                       return;
                     }

                     const auto& binding = impl_->curveBindings_[trackIndex];
                     auto layer = composition->layerById(binding.layerId);
                     if (!layer) {
                       return;
                     }
                     const auto property = findLayerPropertyByPath(layer, binding.propertyPath);
                     if (!property) {
                       return;
                     }

                     const auto& track = impl_->curveTracks_[trackIndex];
                     if (keyIndex < 0 || keyIndex >= static_cast<int>(track.keys.size())) {
                       return;
                     }
                      const auto& key = track.keys[keyIndex];
                      const double fps = timelineFrameRateFallback(composition);
                      const int64_t fpsInt = std::max<int64_t>(
                          1, static_cast<int64_t>(std::llround(fps)));
                      const int64_t targetFrame =
                          static_cast<int64_t>(std::llround(key.frame));
                      // 別スケールで書かれたキーも拾えるようフレーム番号で照合する。
                      const auto storedKeyframes = property->getKeyFrames();
                      const auto stored = std::find_if(
                          storedKeyframes.cbegin(), storedKeyframes.cend(),
                          [targetFrame, fpsInt](
                              const ArtifactCore::KeyFrame& keyframe) {
                            return keyframe.time.rescaledTo(fpsInt) ==
                                   targetFrame;
                          });
                      if (stored == storedKeyframes.cend()) {
                        return;
                      }
                      const RationalTime storedTime = stored->time;
                     const QVector<KeyframePropertyRef> refs = {
                         KeyframePropertyRef{binding.layerId, binding.propertyPath}};
                     const auto beforeSnapshots =
                         captureKeyframePropertySnapshots(composition, refs);
                      property->removeKeyFrame(storedTime);
                     layer->setDirty(LayerDirtyFlag::Property);
                     layer->changed();
                     const auto afterSnapshots =
                         captureKeyframePropertySnapshots(composition, refs);
                     bool accepted = true;
                     if (auto* mgr = UndoManager::instance()) {
                       accepted = mgr->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
                           QStringLiteral("Delete Curve Keyframe"),
                           [composition, afterSnapshots]() {
                             return applyKeyframePropertySnapshots(composition,
                                                                    afterSnapshots);
                           },
                           [composition, beforeSnapshots]() {
                             return applyKeyframePropertySnapshots(composition,
                                                                    beforeSnapshots);
                           }));
                       if (!accepted) {
                         applyKeyframePropertySnapshots(composition, beforeSnapshots);
                       }
                     }
                     if (!accepted) {
                       refreshCurveEditorTracks();
                       return;
                     }
                     refreshCurveEditorTracks();
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<CurveEditorCurrentFrameChangedEvent>(
      [this](const CurveEditorCurrentFrameChangedEvent &event) {
                     setCurrentFrameForAll(static_cast<double>(event.frame));
                     syncPlayheadOverlay();
                     if (auto *app = ArtifactApplicationManager::instance()) {
                       if (auto *ctx = app->activeContextService()) {
                         ctx->seekToFrame(event.frame);
                       }
                     }
      }));
  if (!impl_->curveEditorRefreshTimer_) {
    impl_->curveEditorRefreshTimer_ = new QTimer(this);
    impl_->curveEditorRefreshTimer_->setSingleShot(true);
    QObject::connect(impl_->curveEditorRefreshTimer_, &QTimer::timeout, this,
                     [this]() { refreshCurveEditorTracks(); });
  }
  // auto layerTimelinePanel = new ArtifactLayerTimelinePanelWrapper();
  // layerTimelinePanel->setMinimumWidth(220);
  // layerTimelinePanel->setMaximumWidth(320);

  impl_->gpuTimelineWindow_ = new ArtifactDiligentTimelineRenderWindow();
  // GPU presentation uses the established QWidget editor for hit testing and
  // undo-backed mutations until the curve and timeline interaction models are
  // fully moved behind the shared Diligent surface.
  impl_->gpuTimelineWindow_->setInputTarget(painterTrackView);
  const QPointer<ArtifactTimelineTrackPainterView> wheelTarget(painterTrackView);
  impl_->gpuTimelineWindow_->setWheelInputHandler(
      [wheelTarget](const QPointF& position, const QPoint& angleDelta,
                    const Qt::KeyboardModifiers modifiers) {
        return wheelTarget && wheelTarget->handleNavigationWheel(
            position, angleDelta, modifiers);
      });
  const QPointer<ArtifactTimelineTrackPainterView> panTarget(painterTrackView);
  impl_->gpuTimelineWindow_->setPanInputHandler(
      [panTarget](const Qt::MouseButton button, const QPointF& position,
                  const Qt::MouseButtons buttons,
                  const Qt::KeyboardModifiers modifiers) {
        return panTarget && panTarget->handleNavigationPan(
            button, position, buttons, modifiers);
      });
  const QPointer<ArtifactTimelineTrackPainterView> interactionTarget(painterTrackView);
  impl_->gpuTimelineWindow_->setInteractionStateProvider([interactionTarget]() {
    return interactionTarget && interactionTarget->isInteracting();
  });
  impl_->gpuTimelineWindow_->setInputUpdatedCallback([this]() {
    if (impl_ && impl_->gpuTimelinePreviewEnabled_) {
      syncGpuTimelineSnapshot();
    }
  });
  impl_->gpuTimelineContainer_ = QWidget::createWindowContainer(
      impl_->gpuTimelineWindow_, this);
  impl_->gpuTimelineContainer_->setFocusPolicy(Qt::StrongFocus);

  impl_->gpuCurveWindow_ = new ArtifactDiligentTimelineRenderWindow();
  impl_->gpuCurveWindow_->setInputTarget(curveEditor);
  impl_->gpuCurveWindow_->setInputUpdatedCallback([this]() {
    if (impl_ && impl_->graphEditorVisible_) {
      syncGpuCurveSnapshot();
    }
  });
  impl_->gpuCurveContainer_ = QWidget::createWindowContainer(
      impl_->gpuCurveWindow_, this);
  impl_->gpuCurveContainer_->setFocusPolicy(Qt::StrongFocus);

  auto *rightPanel = createTimelineRightPanel(
      timeNavigatorWidget, scrubBar, workAreaWidget, painterTrackView,
      impl_->gpuTimelineContainer_, impl_->gpuCurveContainer_, nullptr,
      curveFooter, curveEditor, this);
  impl_->rightPanel_ = rightPanel;
  impl_->timelinePainterPage_ = timelineRightPanelPainterPage(rightPanel);
  impl_->timelineGpuPage_ = timelineRightPanelGpuPage(rightPanel);
  impl_->curveEditorPage_ = timelineRightPanelCurveEditorPage(rightPanel);
  impl_->timelineModeStack_ = timelineRightPanelModeStack(rightPanel);

  auto *headerSeekFilter =
      new HeaderSeekFilter(painterTrackView, scrubBar, applyTimelineSeek,
                           rightPanel);
  headerSeekFilter->setDebugCallback([this](const QString &msg) {
    timelineDebugMessage(msg);
  });
  timeNavigatorWidget->installEventFilter(headerSeekFilter);
  scrubBar->installEventFilter(headerSeekFilter);
  workAreaWidget->installEventFilter(headerSeekFilter);

  auto *headerScrollFilter =
      new HeaderScrollFilter(
          painterTrackView,
          [this](double offset) {
            syncTimelineHorizontalOffset(offset);
          },
          rightPanel);
  rightPanel->installEventFilter(headerScrollFilter);
  timeNavigatorWidget->installEventFilter(headerScrollFilter);
  scrubBar->installEventFilter(headerScrollFilter);
  workAreaWidget->installEventFilter(headerScrollFilter);

  // Migrated from Qt signal connections for verticalOffsetChanged to a single
  // EventBus subscription. Both panels (TrackPainterView and LayerPanel) publish
  // TimelineVerticalScrollEvent; we sync the other panel via
  // syncTimelineVerticalOffset() with a re-entry guard to prevent feedback.
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<TimelineVerticalScrollEvent>(
          [this](const TimelineVerticalScrollEvent &e) {
            syncTimelineVerticalOffset(e.offset);
          }));

  if (painterTrackView) {
    auto *viewResizeFilter =
        new ViewportResizeFilter(rightPanel, updateViewportAfterResize, rightPanel);
    painterTrackView->installEventFilter(viewResizeFilter);
  }

  impl_->playbackVisualTimer_ = new QTimer(this);
  impl_->playbackVisualTimer_->setTimerType(Qt::PreciseTimer);
  impl_->playbackVisualTimer_->setInterval(16);
  impl_->audioPreviewStopTimer_ = new QTimer(this);
  impl_->audioPreviewStopTimer_->setSingleShot(true);
  QObject::connect(impl_->audioPreviewStopTimer_, &QTimer::timeout, this,
                   [this]() {
                     if (!impl_ || !impl_->audioPreviewActive_) {
                       return;
                     }
                     impl_->audioPreviewActive_ = false;
                     if (auto *playback = ArtifactPlaybackService::instance()) {
                       playback->pauseAndGoToFrame(FramePosition(impl_->audioPreviewFrame_));
                     }
                   });
  const auto updateSmoothPlaybackPlayhead = [this]() {
    if (!impl_ || !impl_->painterTrackView_) {
      return;
    }
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback || !playback->isPlaying()) {
      if (impl_->playbackVisualTimer_) {
        impl_->playbackVisualTimer_->stop();
      }
      return;
    }

    const double elapsedSeconds =
        impl_->playbackVisualClock_.isValid()
            ? static_cast<double>(impl_->playbackVisualClock_.elapsed()) / 1000.0
            : 0.0;
    double visualFrame = impl_->playbackVisualBaseFrame_ +
                         elapsedSeconds * impl_->playbackVisualRateFps_ *
                             impl_->playbackVisualSpeed_;
    const FrameRange range = playback->frameRange();
    const double startFrame = static_cast<double>(std::min(range.start(), range.end()));
    const double endFrame = static_cast<double>(std::max(range.start(), range.end()));

    // The engine's every-frame policy deliberately slows down when rendering
    // cannot sustain realtime.  Do not let the wall-clock interpolation run
    // several frames ahead and then jump backwards when the next presented
    // frame arrives.  Interpolate only through the interval immediately after
    // the latest authoritative frame; under load the playhead will wait at the
    // next frame instead of oscillating.
    const double authoritativeFrame = std::clamp(
        impl_->playbackVisualPresentedFrame_, startFrame, endFrame);
    if (impl_->playbackVisualSpeed_ >= 0.0) {
      visualFrame = std::clamp(
          visualFrame, authoritativeFrame,
          std::min(endFrame, authoritativeFrame + 1.0));
    } else {
      visualFrame = std::clamp(
          visualFrame, std::max(startFrame, authoritativeFrame - 1.0),
          authoritativeFrame);
    }
    visualFrame = std::clamp(visualFrame, startFrame, endFrame);

    impl_->currentFrame_ = visualFrame;
    impl_->painterTrackView_->setCurrentFrame(visualFrame);
    // Follow the same fractional position that is drawn, not the integer
    // frame notifications arriving between visual timer ticks.
    const double ppf = std::max(0.001, impl_->painterTrackView_->pixelsPerFrame());
    const double playheadX = visualFrame * ppf -
                            impl_->painterTrackView_->horizontalOffset();
    constexpr double kFollowMargin = 24.0;
    const double followX = std::max(
        kFollowMargin,
        static_cast<double>(impl_->painterTrackView_->width()) - kFollowMargin);
    if (playheadX < kFollowMargin || playheadX > followX) {
      const double targetX = playheadX < kFollowMargin ? kFollowMargin : followX;
      syncTimelineHorizontalOffset(
          std::max(0.0, visualFrame * ppf - targetX));
    }
    if (impl_->navigator_) {
      impl_->navigator_->setCurrentFrame(visualFrame);
    }
    if (impl_->scrubBar_) {
      const QSignalBlocker blocker(impl_->scrubBar_);
      impl_->scrubBar_->setVisualFrame(visualFrame);
    }
    syncPlayheadOverlay();
    // GPU playback needs its own dynamic submission; static geometry is cached.
    syncGpuTimelineSnapshot();
    if (impl_->curveEditor_) {
      impl_->curveEditor_->setCurrentFrame(static_cast<int64_t>(std::llround(visualFrame)));
    }
    if (impl_->graphEditorVisible_) syncGpuCurveSnapshot();
  };
  QObject::connect(impl_->playbackVisualTimer_, &QTimer::timeout, this,
                   updateSmoothPlaybackPlayhead);
  const auto requestCacheVisualRefresh = [this]() {
    if (!impl_ || impl_->cacheVisualRefreshPending_.exchange(true)) {
      return;
    }

    // Cache snapshots query every timeline frame.  Coalesce cache notifications
    // before taking that snapshot so repaint pressure cannot stall the visual
    // playhead timer.  The context object cancels this work during teardown.
    QMetaObject::invokeMethod(
        this,
        [this]() {
          if (!impl_) {
            return;
          }
          QTimer::singleShot(66, this, [this]() {
            if (!impl_) {
              return;
            }
            impl_->cacheVisualRefreshPending_.store(false);
            updateCacheVisuals();
          });
        },
        Qt::QueuedConnection);
  };
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<PlaybackRamPreviewStateChangedEvent>(
          [requestCacheVisualRefresh](const PlaybackRamPreviewStateChangedEvent &) {
            requestCacheVisualRefresh();
          }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<PlaybackRamPreviewStatsChangedEvent>(
          [requestCacheVisualRefresh](const PlaybackRamPreviewStatsChangedEvent &) {
            requestCacheVisualRefresh();
          }));

  const auto restartSmoothPlaybackPlayhead = [this]() {
    if (!impl_) {
      return;
    }
    auto* playback = ArtifactPlaybackService::instance();
    if (!playback || !playback->isPlaying()) {
      return;
    }
    impl_->playbackVisualBaseFrame_ =
        static_cast<double>(playback->currentFrame().framePosition());
    impl_->playbackVisualPresentedFrame_ = impl_->playbackVisualBaseFrame_;
    impl_->playbackVisualRateFps_ = safeTimelineFrameRate(
        static_cast<double>(playback->frameRate().framerate()));
    impl_->playbackVisualSpeed_ =
        static_cast<double>(playback->playbackSpeed());
    impl_->playbackVisualClock_.restart();
    if (impl_->playbackVisualTimer_ && !impl_->playbackVisualTimer_->isActive()) {
      impl_->playbackVisualTimer_->start();
    }
  };

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<FrameChangedEvent>(
          [this, scrubBar, restartSmoothPlaybackPlayhead,
           updateSmoothPlaybackPlayhead,
           requestCacheVisualRefresh](const FrameChangedEvent &event) {
            if (impl_->compositionId_.isNil() ||
                event.compositionId != impl_->compositionId_.toString()) {
              return;
            }

            const FramePosition frame(event.frame);
            impl_->playbackVisualPresentedFrame_ =
                static_cast<double>(frame.framePosition());
            impl_->lastInteractiveSeekFrame_ = frame.framePosition();
            const bool isPlaying = ArtifactPlaybackService::instance() &&
                                   ArtifactPlaybackService::instance()->isPlaying();
            if (impl_->curveEditor_ && !isPlaying) {
              impl_->curveEditor_->setCurrentFrame(frame.framePosition());
            }
            if (!isPlaying) {
              const QSignalBlocker blocker(scrubBar);
              setCurrentFrameForAll(static_cast<double>(frame.framePosition()));
              syncPlayheadOverlay();
            } else if (impl_->timeCodeWidget_) {
              impl_->timeCodeWidget_->updateTimeCode(frame.framePosition());
            }
            if (isPlaying) {
              // Only re-anchor the smooth interpolation clock on large drift
              // (audio sync correction, seek). Normal per-frame events must NOT
              // reset the clock — that causes the saw-tooth "breaststroke" stutter.
              const bool timerRunning = impl_->playbackVisualTimer_ &&
                                        impl_->playbackVisualTimer_->isActive();
              if (!timerRunning) {
                restartSmoothPlaybackPlayhead();
              } else if (impl_->playbackVisualClock_.isValid()) {
                const double elapsedSec =
                    static_cast<double>(impl_->playbackVisualClock_.elapsed()) / 1000.0;
                const double visualFrame = impl_->playbackVisualBaseFrame_ +
                                           elapsedSec * impl_->playbackVisualRateFps_ *
                                               impl_->playbackVisualSpeed_;
                const double actualFrame =
                    static_cast<double>(frame.framePosition());
                if (std::abs(actualFrame - visualFrame) > 1.5) {
                  restartSmoothPlaybackPlayhead();
                }
              } else {
                restartSmoothPlaybackPlayhead();
              }
              updateSmoothPlaybackPlayhead();
            }

            // Cache-bar state is independent from the playhead.  Taking its
            // full snapshot per FrameChangedEvent used to make timeline length
            // directly affect playback smoothness, so only cache events may
            // request the coalesced refresh.
            if (!isPlaying) {
              requestCacheVisualRefresh();
            }
            if (!isPlaying) {
              updateSelectionState();
              if (frame.framePosition() % 15 == 0) {
                updateKeyframeState();
              }
            }
          }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<PlaybackSpeedChangedEvent>(
          [restartSmoothPlaybackPlayhead](const PlaybackSpeedChangedEvent &) {
            restartSmoothPlaybackPlayhead();
          }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<WorkAreaChangedEvent>(
          [this](const WorkAreaChangedEvent &event) {
            if (!impl_ || impl_->compositionId_.isNil() ||
                event.compositionId != impl_->compositionId_.toString()) {
              return;
            }
            syncWorkAreaFromCurrentComposition();
          }));
  QTimer::singleShot(0, this, [updateZoom]() { updateZoom(); });

  // Ŝ̃^CCXvb^[
  auto mainSplitter = impl_->mainSplitter_ = new QSplitter(Qt::Horizontal);
  mainSplitter->setObjectName(QStringLiteral("timelineMainSplitter"));
  mainSplitter->setHandleWidth(4);
  mainSplitter->addWidget(leftPanel);
  mainSplitter->addWidget(rightPanel);
  mainSplitter->setChildrenCollapsible(false);
  leftPanel->setMinimumWidth(360);
  rightPanel->setMinimumWidth(480);
  // mainSplitter->addWidget(leftSplitter);

  // The adopted layout gives the property table enough room for Layer,
  // Value, Parent and Blend without compressing the editing surface.
  mainSplitter->setStretchFactor(0, 44);
  mainSplitter->setStretchFactor(1, 56);
  mainSplitter->setSizes({800, 1020});

  auto label = new ArtifactTimelineBottomLabel();
  impl_->timelineLabel_ = label;

  auto layout = impl_->timelineLayout_ = new QVBoxLayout();
  layout->addWidget(headerWidget);
  layout->addWidget(curveHeader);
  curveHeader->hide();
  layout->addWidget(mainSplitter);
  layout->addWidget(label);
  layout->setSpacing(0);
  layout->setContentsMargins(0, 0, 0, 0);

  setLayout(layout);

  // EventBus に載っている広域状態変化を購読する
  // scheduleRefresh: ProjectChangedEvent と LayerChangedEvent が同一フレームで両方発火しても
  // refreshTracks() が 1 回だけ実行されるようにデバウンスする。
  const auto scheduleRefresh = [this]() {
    if (!impl_->pendingRefresh_) {
      impl_->pendingRefresh_ = true;
      QMetaObject::invokeMethod(
          this,
          [this]() {
            if (!impl_) return;
            impl_->pendingRefresh_ = false;
            if (!impl_->painterTrackView_) return;
            refreshTracks();
            updateSelectionState();
          },
          Qt::QueuedConnection);
    }
  };
  const auto scheduleSelectionSync = [this, syncPainterSelectionState](bool forceRefresh = false) {
    if (forceRefresh) {
      impl_->pendingSelectionSyncForceRefresh_ = true;
    }
    if (!impl_->pendingSelectionSync_) {
      impl_->pendingSelectionSync_ = true;
      QMetaObject::invokeMethod(
          this,
          [this, syncPainterSelectionState]() {
            if (!impl_) {
              return;
            }
            const bool forceRefreshNow = impl_->pendingSelectionSyncForceRefresh_;
            impl_->pendingSelectionSync_ = false;
            impl_->pendingSelectionSyncForceRefresh_ = false;
            if (!impl_->painterTrackView_) {
              return;
            }
            syncPainterSelectionState(forceRefreshNow);
            updateSelectionState();
            updateSearchState();
            updateKeyframeState();
          },
          Qt::QueuedConnection);
    }
  };

  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<ProjectChangedEvent>(
          [this, scheduleRefresh](const ProjectChangedEvent&) {
            if (!impl_ || !impl_->painterTrackView_) return;
            scheduleRefresh();
          }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<LayerChangedEvent>(
          [this, scheduleSelectionSync](const LayerChangedEvent& event) {
            if (event.changeType == LayerChangedEvent::ChangeType::FrameReady) return;
            // The global bus is also used by render-worker snapshot creation.
            // Always cross back to this widget's thread before touching tracks
            // or tooltip state.
            QMetaObject::invokeMethod(
                this,
                [this, event, scheduleSelectionSync]() {
                  if (!impl_) {
                    return;
                  }
                  if (event.changeType == LayerChangedEvent::ChangeType::Created) {
                    onLayerCreated(CompositionID(event.compositionId),
                                   LayerID(event.layerId));
                  } else if (event.changeType == LayerChangedEvent::ChangeType::Removed) {
                    onLayerRemoved(CompositionID(event.compositionId),
                                   LayerID(event.layerId));
                  } else {
                    if (!impl_->painterTrackView_ ||
                        impl_->compositionId_.isNil() ||
                        event.compositionId != impl_->compositionId_.toString()) {
                      return;
                    }
                    scheduleSelectionSync(true);
                  }
                },
                Qt::QueuedConnection);
          }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<SelectionChangedEvent>(
          [this, scheduleSelectionSync](const SelectionChangedEvent&) {
            if (!impl_ || !impl_->painterTrackView_) {
              return;
            }
            scheduleSelectionSync(true);
            if (impl_->curveEditor_ && impl_->graphEditorVisible_) {
              QMetaObject::invokeMethod(
                  this,
                  [this]() {
                    if (!impl_) {
                      return;
                    }
                    refreshCurveEditorTracks();
                  },
                  Qt::QueuedConnection);
            }
          }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<LayerSelectionChangedEvent>(
          [this, scheduleSelectionSync](const LayerSelectionChangedEvent&) {
            if (!impl_ || !impl_->painterTrackView_) {
              return;
            }
            scheduleSelectionSync();
            if (impl_->curveEditor_ && impl_->graphEditorVisible_) {
              QMetaObject::invokeMethod(
                  this,
                  [this]() {
                    if (!impl_) {
                      return;
                    }
                    refreshCurveEditorTracks();
                  },
                  Qt::QueuedConnection);
            }
          }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<CurrentCompositionChangedEvent>(
          [this](const CurrentCompositionChangedEvent& event) {
            if (event.compositionId.trimmed().isEmpty()) {
              return;
            }
            const CompositionID compositionId(event.compositionId);
            if (!impl_ || compositionId == impl_->compositionId_) {
              return;
            }
            QMetaObject::invokeMethod(
                this,
                [this, compositionId]() {
                  if (!impl_) {
                    return;
                  }
                  setComposition(compositionId);
                },
                Qt::QueuedConnection);
          }));
  // 再生停止/一時停止時に、再生中スキップしていたUI更新を実行する
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<PlaybackStateChangedEvent>(
          [this, restartSmoothPlaybackPlayhead](const PlaybackStateChangedEvent &event) {
            if (event.state == ArtifactCore::PlaybackState::Playing) {
              restartSmoothPlaybackPlayhead();
              return;
            }
            if (event.state == ArtifactCore::PlaybackState::Stopped ||
                event.state == ArtifactCore::PlaybackState::Paused) {
              if (impl_->playbackVisualTimer_) {
                impl_->playbackVisualTimer_->stop();
              }
              if (impl_->audioPreviewStopTimer_) {
                impl_->audioPreviewStopTimer_->stop();
              }
              impl_->audioPreviewActive_ = false;
              if (auto* playback = ArtifactPlaybackService::instance()) {
                const double frame =
                    static_cast<double>(playback->currentFrame().framePosition());
                setCurrentFrameForAll(frame);
                syncPlayheadOverlay();
              }
              updateCacheVisuals();
              updateSelectionState();
              updateKeyframeState();
            }
          }));
  // The Diligent surface is the default display path so the adopted timeline
  // design can be iterated against the real GPU surface. Set the environment
  // variable to 0 to force the established QWidget/QPainter fallback.
  if (!qEnvironmentVariableIsSet("ARTIFACT_GPU_TIMELINE_PREVIEW") ||
      qEnvironmentVariableIntValue("ARTIFACT_GPU_TIMELINE_PREVIEW") > 0) {
    setGpuTimelinePreviewEnabled(true);
  }
  updateShortcuts();
  QPointer<ArtifactTimelineWidget> guard(this);
  impl_->shortcutListenerToken_ =
      ArtifactCore::ShortcutBindings::instance().addChangeListener(
          [this, guard](ArtifactCore::ShortcutId) {
            if (!guard || !impl_) {
              return;
            }
            updateShortcuts();
          });
  qInfo() << "[TimelineWidget][Ctor] total ms=" << ctorTimer.elapsed();
}

void ArtifactTimelineWidget::updateShortcuts() {
  if (!impl_) {
    return;
  }
  auto& bindings = ArtifactCore::ShortcutBindings::instance();
  auto apply = [&bindings](QShortcut* shortcut, ArtifactCore::ShortcutId id) {
    if (shortcut) {
      shortcut->setKey(bindings.shortcut(id));
    }
  };
  apply(impl_->focusSearchShortcut_, ArtifactCore::ShortcutId::TimelineFocusSearch);
  apply(impl_->clearSearchShortcut_, ArtifactCore::ShortcutId::TimelineClearSearch);
  apply(impl_->selectionToolShortcut_, ArtifactCore::ShortcutId::TimelineSelectionTool);
  apply(impl_->handToolShortcut_, ArtifactCore::ShortcutId::TimelineHandTool);
  apply(impl_->zoomToolShortcut_, ArtifactCore::ShortcutId::TimelineZoomTool);
  apply(impl_->rotateToolShortcut_, ArtifactCore::ShortcutId::TimelineRotateTool);
  apply(impl_->slideToolShortcut_, ArtifactCore::ShortcutId::TimelineSlideTool);
}

ArtifactTimelineWidget::~ArtifactTimelineWidget() {
  if (impl_ && impl_->shortcutListenerToken_ != 0) {
    ArtifactCore::ShortcutBindings::instance().removeChangeListener(
        impl_->shortcutListenerToken_);
    impl_->shortcutListenerToken_ = 0;
  }
  if (impl_) {
    if (impl_->gpuTimelineSnapshotTimer_) {
      impl_->gpuTimelineSnapshotTimer_->stop();
    }

    // Window containers own native QWindows.  Tear them down while this
    // QWidget and its callbacks are still valid; otherwise QWindow teardown
    // can dispatch a native parent-change event after Impl has gone away.
    const auto detachGpuWindow = [](ArtifactDiligentTimelineRenderWindow* window) {
      if (!window) {
        return;
      }
      window->setInputTarget(nullptr);
      window->setWheelInputHandler({});
      window->setPanInputHandler({});
      window->setInputUpdatedCallback({});
      window->setInteractionStateProvider({});
      QCoreApplication::removePostedEvents(window);
    };
    detachGpuWindow(impl_->gpuTimelineWindow_);
    detachGpuWindow(impl_->gpuCurveWindow_);

    delete impl_->gpuTimelineContainer_;
    impl_->gpuTimelineContainer_ = nullptr;
    impl_->gpuTimelineWindow_ = nullptr;
    delete impl_->gpuCurveContainer_;
    impl_->gpuCurveContainer_ = nullptr;
    impl_->gpuCurveWindow_ = nullptr;
  }
  delete impl_;
}

void ArtifactTimelineWidget::zoomLevelChanged(const double zoomPercent) {
  ArtifactCore::globalEventBus().publish<TimelineZoomLevelChangedEvent>(
      TimelineZoomLevelChangedEvent{zoomPercent});
}

void ArtifactTimelineWidget::timelineDebugMessage(const QString& message) {
  ArtifactCore::globalEventBus().publish<TimelineDebugMessageEvent>(
      TimelineDebugMessageEvent{message});
}

void ArtifactTimelineWidget::setComposition(const CompositionID &id) {
  impl_->compositionId_ = id;
  impl_->selectedTimelineTransitionId_.clear();
  if (impl_->timelineLabel_) {
    impl_->timelineLabel_->setCompositionSummary(QStringLiteral("Composition"), 24.0);
    impl_->timelineLabel_->setCurrentFrame(0);
    impl_->timelineLabel_->setZoomPercent(100.0);
  }
  impl_->audioWaveformCache_.clear();
  impl_->pendingAudioWaveformBuilds_.clear();
  impl_->lastAutoScrolledLayerId_ = LayerID();
  if (impl_->layerTimelinePanel_) {
    impl_->layerTimelinePanel_->setComposition(id);
  }

  if (impl_->painterTrackView_) {
    impl_->painterTrackView_->setCompositionMarkers({});
    impl_->compositionChangedSubscription_.disconnect();
    impl_->markerChangedSubscription_.disconnect();
    struct UpdateRestoreGuard {
      QWidget* widget = nullptr;
      bool restore = true;
      ~UpdateRestoreGuard() {
        if (widget) {
          widget->setUpdatesEnabled(restore);
          widget->update();
        }
      }
    };
    const bool restoreUpdates = updatesEnabled();
    setUpdatesEnabled(false);
    UpdateRestoreGuard restoreGuard{this, restoreUpdates};

    if (auto svc = ArtifactProjectService::instance()) {
      auto res = svc->findComposition(id);
      if (res.success && !res.ptr.expired()) {
        auto comp = res.ptr.lock();
        if (impl_->timelineLabel_) {
          impl_->timelineLabel_->setCompositionSummary(
              comp->settings().compositionName().toQString(),
              comp->frameRate().framerate());
        }
        
        // Listen to composition-level changes via the shared internal event bus.
        const QString compositionId = comp->id().toString();
        impl_->compositionChangedSubscription_ =
            impl_->eventBus_.subscribe<CompositionChangedEvent>(
                [this, compositionId](const CompositionChangedEvent& event) {
                  if (event.compositionId != compositionId) {
                    return;
                  }
                  if (!impl_ || impl_->pendingCompositionRefresh_) {
                    return;
                  }
                  impl_->pendingCompositionRefresh_ = true;
                  QMetaObject::invokeMethod(this, [this]() {
                    if (!impl_) {
                      return;
                    }
                    impl_->pendingCompositionRefresh_ = false;
                    if (auto svc = ArtifactProjectService::instance()) {
                      if (auto refreshed = svc->currentComposition().lock()) {
                        impl_->painterTrackView_->setCompositionMarkers(
                            compositionMarkerVisuals(refreshed));
                      }
                    }
                    syncWorkAreaFromCurrentComposition();
                    refreshTracks();
                  }, Qt::QueuedConnection);
                });
        impl_->markerChangedSubscription_ =
            impl_->eventBus_.subscribe<PlaybackInOutPointsChangedEvent>(
                [this](const PlaybackInOutPointsChangedEvent&) {
                  if (!impl_ || impl_->pendingCompositionRefresh_) {
                    return;
                  }
                  QMetaObject::invokeMethod(this, [this]() {
                    if (!impl_) {
                      return;
                    }
                    if (auto svc = ArtifactProjectService::instance()) {
                      if (auto refreshed = svc->currentComposition().lock()) {
                        impl_->painterTrackView_->setCompositionMarkers(
                            compositionMarkerVisuals(refreshed));
                      }
                    }
                  }, Qt::QueuedConnection);
                });

        const QString compositionLabel =
            comp->settings().compositionName().toQString().trimmed();
        setWindowTitle(compositionLabel.isEmpty() ? id.toString()
                                                  : compositionLabel);
        if (auto *app = ArtifactApplicationManager::instance()) {
          if (auto *ctx = app->activeContextService()) {
            ctx->setActiveComposition(comp);
          }
          if (auto *selectionManager = app->layerSelectionManager()) {
            selectionManager->setActiveComposition(comp);
          }
        }
        const int totalFrames = static_cast<int>(
            timelineCompositionFrameCount(comp, kDefaultTimelineFrames));
        if (auto *playbackService = ArtifactPlaybackService::instance()) {
          playbackService->setCurrentComposition(comp);
        }
        ArtifactAudioScrubController::instance().setComposition(comp);
        impl_->painterTrackView_->setDurationFrames(static_cast<double>(totalFrames));
        impl_->painterTrackView_->setCompositionMarkers(
            compositionMarkerVisuals(comp));
        syncWorkAreaFromCurrentComposition();
        if (impl_->scrubBar_) {
          impl_->scrubBar_->setTotalFrames(std::max(1, totalFrames));
          impl_->scrubBar_->setCurrentFrame(FramePosition(0));
          // FPS をスクラブバーに反映
          if (comp) {
            const double rawFps = comp->frameRate().framerate();
            const double safeFps = std::isfinite(rawFps) && rawFps > 0.0
                                       ? std::clamp(rawFps, 1.0, 10000.0)
                                       : 30.0;
            impl_->scrubBar_->setFps(
                static_cast<int>(std::llround(safeFps)));
          }
          if (impl_->timeCodeWidget_) {
            impl_->timeCodeWidget_->setFps(impl_->scrubBar_->fps());
          }
        }
        if (impl_->navigator_) {
          impl_->navigator_->setTotalFrames(std::max(1, totalFrames));
        }
        setCurrentFrameForAll(0.0);
        syncPlayheadOverlay();
        if (auto *app = ArtifactApplicationManager::instance()) {
          if (auto *ctx = app->activeContextService()) {
            ctx->seekToFrame(0);
          }
        }
        QTimer::singleShot(0, this, [this]() {
          if (!impl_) {
            return;
          }
          syncTimelineViewportFromNavigator();
          updateKeyframeState();
        });

        refreshTracks();
        updateSearchState();
        updateKeyframeState();
        if (impl_->curveEditor_ && impl_->graphEditorVisible_) {
          refreshCurveEditorTracks();
        }
      }
    }
  }
  updateSelectionState();
  updateSearchState();
}

void ArtifactTimelineWidget::setCollaborationLockedLayers(
    const QVector<LayerID>& layerIds) {
  if (impl_ && impl_->layerTimelinePanel_) {
    impl_->layerTimelinePanel_->setCollaborationLockedLayers(layerIds);
  }
}

void ArtifactTimelineWidget::setSelectedPropertyPaths(const QSet<QString>& propertyPaths) {
  if (!impl_ || impl_->selectedPropertyPaths_ == propertyPaths) return;
  impl_->selectedPropertyPaths_ = propertyPaths;
  if (impl_->painterTrackView_) {
    impl_->painterTrackView_->setSelectedPropertyPaths(propertyPaths);
  }
  refreshCurveEditorTracks();
  updateCurvePropertyList();
}

QSet<QString> ArtifactTimelineWidget::selectedPropertyPaths() const {
  return impl_ ? impl_->selectedPropertyPaths_ : QSet<QString>{};
}

void ArtifactTimelineWidget::onLayerCreated(const CompositionID &compId,
                                            const LayerID &lid) {
  if (compId != impl_->compositionId_)
    return;
  if (!impl_->painterTrackView_)
    return;

  qDebug() << "[ArtifactTimelineWidget::onLayerCreated] Layer created:"
           << lid.toString();
  refreshTracks();
  updateSelectionState();
}

void ArtifactTimelineWidget::onLayerRemoved(const CompositionID &compId,
                                            const LayerID &lid) {
  if (compId != impl_->compositionId_)
    return;
  qDebug() << "[ArtifactTimelineWidget::onLayerRemoved] Layer removed:"
           << lid.toString();
  impl_->audioWaveformCache_.remove(audioWaveformCacheKey(compId, lid));
  refreshTracks();
  updateSelectionState();
}

void ArtifactTimelineWidget::onShyChanged(bool active) {
  impl_->shyActive_ = active;
  if (impl_->layerTimelinePanel_) {
    refreshTracks();
  }
}

void ArtifactTimelineWidget::refreshTracks() {
  if (!impl_->painterTrackView_)
    return;

  if (impl_->sourceThumbnailFuture_.isValid()) {
    if (impl_->sourceThumbnailFuture_.isFinished()) {
      const QString completedKey = impl_->sourceThumbnailActiveKey_;
      QVector<QImage> thumbnails = impl_->sourceThumbnailFuture_.result();
      impl_->sourceThumbnailFuture_ = QFuture<QVector<QImage>>();
      impl_->sourceThumbnailActiveKey_.clear();
      if (!completedKey.isEmpty()) {
        if (impl_->sourceThumbnailCache_.size() >= 48) {
          impl_->sourceThumbnailCache_.erase(
              impl_->sourceThumbnailCache_.begin());
        }
        impl_->sourceThumbnailCache_.insert(completedKey,
                                            std::move(thumbnails));
      }
    } else if (!impl_->sourceThumbnailPollQueued_) {
      impl_->sourceThumbnailPollQueued_ = true;
      QTimer::singleShot(80, this, [this]() {
        if (!impl_) {
          return;
        }
        impl_->sourceThumbnailPollQueued_ = false;
        refreshTracks();
      });
    }
  }

  if (impl_->inputSurfaceStatusLabel_) {
    const auto state = ArtifactCore::InputSurfaceManager::instance()->state();
    QString status = QStringLiteral("Input: %1")
                         .arg(inputSurfaceModeLabel(state));
    if (state.armed) {
      status += QStringLiteral(" · Armed");
    }
    if (state.capturePending) {
      status += QStringLiteral(" · Pending");
    }
    impl_->inputSurfaceStatusLabel_->setText(status);
    impl_->inputSurfaceStatusLabel_->setToolTip(
        QStringLiteral("Input surface: %1 | quantize: %2 | target: %3")
            .arg(inputSurfaceModeLabel(state),
                 state.quantizeToFrame ? QStringLiteral("frame")
                                       : QStringLiteral("free"),
                 state.targetId.isEmpty() ? QStringLiteral("none")
                                          : state.targetId));
  }

  const auto composition = safeCompositionLookup(impl_->compositionId_);
  const double compositionFps = timelineFrameRateFallback(composition);
  QSet<LayerID> selectedLayerIds;
  if (auto* app = ArtifactApplicationManager::instance()) {
    if (auto* selectionManager = app->layerSelectionManager()) {
      const auto selectedLayers = selectionManager->selectedLayers();
      selectedLayerIds.reserve(selectedLayers.size());
      for (const auto& selectedLayer : selectedLayers) {
        if (selectedLayer) {
          selectedLayerIds.insert(selectedLayer->id());
        }
      }
      if (selectedLayerIds.isEmpty()) {
        if (const auto currentLayer = selectionManager->currentLayer()) {
          selectedLayerIds.insert(currentLayer->id());
        }
      }
    }
  }

  QVector<TimelineRowDescriptor> visibleRows;
  if (impl_->layerTimelinePanel_) {
    visibleRows = impl_->layerTimelinePanel_->visibleTimelineRowDescriptors();
  }

  if (!impl_->layerTimelinePanel_) {
    if (composition) {
      auto layers = composition->allLayer();
      std::reverse(layers.begin(), layers.end());
      auto summarizeLayerState = [](const ArtifactAbstractLayerPtr& layer) -> QString {
        if (!layer) {
          return {};
        }
        if (!layer->isVisible()) return QStringLiteral("Hidden");
        if (layer->isLocked()) return QStringLiteral("Locked");
        if (layer->isSolo()) return QStringLiteral("Solo");
        if (layer->isShy()) return QStringLiteral("Shy");
        const bool hasMasks = layer->hasMasks();
        const bool hasMattes = layer->hasEnabledExternalMatteReference();
        if (hasMasks && hasMattes) return QStringLiteral("Mask + Matte");
        if (hasMasks) return QStringLiteral("Masked");
        if (hasMattes) return QStringLiteral("Matted");
        if (layer->hasParent()) return QStringLiteral("Child");
        return {};
      };
      auto summarizeLayerStateTone = [](const ArtifactAbstractLayerPtr& layer) -> LayerPresentationBadgeTone {
        if (!layer) {
          return LayerPresentationBadgeTone::Neutral;
        }
        if (!layer->isVisible()) return LayerPresentationBadgeTone::Neutral;
        if (layer->isLocked() || layer->isShy()) return LayerPresentationBadgeTone::Special;
        if (layer->isSolo()) return LayerPresentationBadgeTone::Motion;
        const bool hasMattes = layer->hasEnabledExternalMatteReference();
        if (layer->hasMasks() || hasMattes) return LayerPresentationBadgeTone::Special;
        if (layer->hasParent()) return LayerPresentationBadgeTone::Container;
        return LayerPresentationBadgeTone::Neutral;
      };
      for (auto &layer : layers) {
        if (!layer)
          continue;
        if (impl_->shyActive_ && layer->isShy())
          continue;
        TimelineRowDescriptor descriptor;
        const auto presentation = describeLayerPresentation(layer);
        descriptor.layerId = layer->id();
        descriptor.kind = TimelineRowKind::Layer;
        descriptor.auxiliaryText = presentation.timelineBadgeText;
        descriptor.auxiliaryTone = presentation.badgeTone;
        descriptor.stateText = summarizeLayerState(layer);
        descriptor.stateTone = summarizeLayerStateTone(layer);
        visibleRows.push_back(std::move(descriptor));
      }
    }
  }

  impl_->trackRows_ = visibleRows;
  impl_->modifiedPropertiesEmpty_ =
      impl_->layerTimelinePanel_ &&
      impl_->layerTimelinePanel_->displayMode() == TimelineLayerDisplayMode::ModifiedProperties &&
      std::none_of(visibleRows.cbegin(), visibleRows.cend(), [](const auto& row) {
        return row.kind == TimelineRowKind::Property;
      });
  QVector<int> trackHeights;
  const int trackCount = std::max(1, static_cast<int>(visibleRows.size()));
  trackHeights.reserve(trackCount);
  for (int i = 0; i < trackCount; ++i) {
    trackHeights.push_back(impl_->layerTimelinePanel_ ? impl_->layerTimelinePanel_->rowHeight() : static_cast<int>(timelineRowHeight()));
  }
  QVector<ArtifactTimelineTrackPainterView::TrackClipVisual> painterClips;
  painterClips.reserve(visibleRows.size());
  int audioTrackCount = 0;
  int waveformReadyCount = 0;
  QString firstWaveformPreview;
  if (impl_->painterTrackView_) {
    impl_->painterTrackView_->setTrackHeights(trackHeights);
  }
  for (int rowIndex = 0; rowIndex < visibleRows.size(); ++rowIndex) {
    const auto &row = visibleRows[rowIndex];
    if (row.kind == TimelineRowKind::Container && composition &&
        !row.nodeId.trimmed().isEmpty()) {
      const auto childIds = composition->groupContainerChildLayerIds(row.nodeId);
      qint64 start = std::numeric_limits<qint64>::max();
      qint64 end = std::numeric_limits<qint64>::min();
      for (const auto& childId : childIds) {
        const auto child = composition->layerById(childId);
        if (!child) continue;
        start = std::min(start, child->inPoint().framePosition());
        end = std::max(end, child->outPoint().framePosition());
      }
      if (start != std::numeric_limits<qint64>::max() && end > start) {
        ArtifactTimelineTrackPainterView::TrackClipVisual visual;
        visual.clipId = row.nodeId;
        visual.trackIndex = rowIndex;
        visual.startFrame = static_cast<double>(start);
        visual.durationFrame = static_cast<double>(end - start);
        visual.trimMinStartFrame = visual.startFrame;
        visual.trimMaxEndFrame = visual.startFrame + visual.durationFrame;
        visual.title = QStringLiteral("%1 · %2 layers")
                           .arg(row.label)
                           .arg(childIds.size());
        visual.fillColor = QColor(74, 85, 96);
        visual.kind = ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::GroupContainer;
        painterClips.push_back(std::move(visual));
      }
      continue;
    }
    if (row.kind == TimelineRowKind::Transition &&
        !row.transitionId.trimmed().isEmpty()) {
      const auto transition = composition
          ? composition->timelineTransitionById(row.transitionId)
          : std::optional<CompositionTimelineTransition>{};
      if (!transition || transition->range.duration() <= 0 ||
          !impl_->painterTrackView_) {
        continue;
      }
      ArtifactTimelineTrackPainterView::TrackClipVisual visual;
      visual.clipId = transition->id;
      visual.trackIndex = rowIndex;
      visual.startFrame = static_cast<double>(transition->range.start());
      visual.durationFrame = static_cast<double>(transition->range.duration());
      visual.trimMinStartFrame = visual.startFrame;
      visual.trimMaxEndFrame = visual.startFrame + visual.durationFrame;
      visual.title = QStringLiteral("%1 \\u2192 %2")
                         .arg(transition->kind, transition->rightClipName);
      visual.fillColor = QColor(77, 108, 144);
      visual.kind = ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Transition;
      painterClips.push_back(std::move(visual));
      continue;
    }
    if (row.kind != TimelineRowKind::Layer || row.layerId.isNil()) {
      continue;
    }
    const int trackIndex = rowIndex;

    const auto layer =
        composition ? composition->layerById(row.layerId) : nullptr;
    if (!layer) {
      continue;
    }

    const double clipStart =
        static_cast<double>(layer->inPoint().framePosition());
    const double clipDuration =
        std::max(1.0, static_cast<double>(layer->outPoint().framePosition() -
                                          layer->inPoint().framePosition()));
    if (impl_->painterTrackView_) {
      const auto audioLayer = ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer);
      ArtifactTimelineTrackPainterView::TrackClipVisual visual;
      visual.clipId = row.layerId.toString();
      visual.layerId = row.layerId;
      visual.trackIndex = trackIndex;
      visual.startFrame = clipStart;
      visual.durationFrame = clipDuration;
      visual.trimMinStartFrame = clipStart;
      visual.trimMaxEndFrame = clipStart + clipDuration;
      visual.selected = selectedLayerIds.contains(row.layerId);
      visual.title = layer->layerName();
      visual.fillColor = layerTimelineColor(layer);
      if (audioLayer) {
        ++audioTrackCount;
        visual.kind = ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Audio;
        visual.audioFadeInFrames = std::clamp(
            static_cast<double>(audioLayer->fadeInSeconds()) * compositionFps,
            0.0, clipDuration);
        visual.audioFadeOutFrames = std::clamp(
            static_cast<double>(audioLayer->fadeOutSeconds()) * compositionFps,
            0.0, clipDuration);
        visual.audioClipGainDb = audioLayer->clipGainDb();
        visual.audioPan = audioLayer->pan();
        visual.audioPlaybackRate = audioLayer->playbackRate();
        visual.audioReversed = audioLayer->isReversed();
        visual.audioMuted = audioLayer->isMuted();
        const QString sourcePath = audioLayer->sourcePath().trimmed();
        if (!sourcePath.isEmpty()) {
          if (!QFileInfo::exists(sourcePath)) {
            visual.sourceState =
                ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Missing;
          } else if (!audioLayer->isLoaded()) {
            visual.sourceState =
                ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Unreadable;
          }
        }
        const QString cacheKey = audioWaveformCacheKey(impl_->compositionId_, row.layerId);
        const QString signature = audioWaveformSignatureForLayer(*layer, compositionFps);
        auto cachedIt = impl_->audioWaveformCache_.find(cacheKey);
        if (cachedIt == impl_->audioWaveformCache_.end() ||
            cachedIt->signature != signature) {
          if (!impl_->pendingAudioWaveformBuilds_.contains(cacheKey)) {
            impl_->pendingAudioWaveformBuilds_.insert(cacheKey);
            const CompositionID compositionId = impl_->compositionId_;
            const LayerID layerId = row.layerId;
            QTimer::singleShot(0, this, [this, cacheKey, signature,
                                         compositionId, layerId, compositionFps]() {
              if (!impl_ || impl_->compositionId_ != compositionId) {
                return;
              }
              auto result = ArtifactProjectService::instance()
                                ? ArtifactProjectService::instance()->findComposition(compositionId)
                                : FindCompositionResult{};
              auto composition = result.success ? result.ptr.lock()
                                                : ArtifactCompositionPtr{};
              auto targetLayer = composition ? composition->layerById(layerId)
                                             : ArtifactAbstractLayerPtr{};
              if (targetLayer) {
                if (auto waveform = buildAudioWaveformForLayer(*targetLayer, compositionFps)) {
                  waveform->signature = signature;
                  impl_->audioWaveformCache_.insert(cacheKey, std::move(*waveform));
                } else {
                  impl_->audioWaveformCache_.remove(cacheKey);
                }
              }
              impl_->pendingAudioWaveformBuilds_.remove(cacheKey);
              if (impl_->compositionId_ == compositionId) {
                refreshTracks();
              }
            });
          }
          cachedIt = impl_->audioWaveformCache_.end();
        }
        if (cachedIt != impl_->audioWaveformCache_.end()) {
          visual.waveformPeaks = cachedIt->peaks;
          visual.waveformRms = cachedIt->rms;
          ++waveformReadyCount;
          if (firstWaveformPreview.isEmpty()) {
            firstWaveformPreview = audioLayer->waveformPreviewSummary();
          }
        }
      } else if (const auto textLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer)) {
        visual.textFontFamily = textLayer->fontFamily().toQString();
        visual.textFontSize = textLayer->fontSize();
        const QString textPreview = textLayer->sourceTextAtFrame(
            static_cast<qint64>(std::llround(std::max(0.0, impl_->currentFrame_))))
            .simplified();
        if (!textPreview.isEmpty()) {
          const QString clippedPreview = textPreview.left(32);
          visual.title = QStringLiteral("%1 · “%2%3”")
                             .arg(layer->layerName(), clippedPreview,
                                  textPreview.size() > clippedPreview.size()
                                      ? QStringLiteral("…")
                                      : QString());
        }
      } else if (const auto shapeLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(layer)) {
        QString shapeLabel;
        switch (shapeLayer->shapeType()) {
        case ShapeType::Rect: shapeLabel = QStringLiteral("Rectangle"); break;
        case ShapeType::Ellipse: shapeLabel = QStringLiteral("Ellipse"); break;
        case ShapeType::Star: shapeLabel = QStringLiteral("Star"); break;
        case ShapeType::Polygon: shapeLabel = QStringLiteral("Polygon"); break;
        case ShapeType::Line: shapeLabel = QStringLiteral("Line"); break;
        case ShapeType::Triangle: shapeLabel = QStringLiteral("Triangle"); break;
        case ShapeType::Square: shapeLabel = QStringLiteral("Square"); break;
        case ShapeType::Arrow: shapeLabel = QStringLiteral("Arrow"); break;
        case ShapeType::Heart: shapeLabel = QStringLiteral("Heart"); break;
        case ShapeType::Diamond: shapeLabel = QStringLiteral("Diamond"); break;
        case ShapeType::Gear: shapeLabel = QStringLiteral("Gear"); break;
        case ShapeType::Cross: shapeLabel = QStringLiteral("Cross"); break;
        }
        visual.title = QStringLiteral("%1 · %2%3")
                           .arg(layer->layerName(), shapeLabel,
                                shapeLayer->hasCustomPath()
                                    ? QStringLiteral(" · Path")
                                    : QString());
        const auto pathVertices = shapeLayer->customPathVerticesView();
        if (pathVertices.size() >= 3) {
          constexpr qsizetype kMaxPreviewVertices = 48;
          const qsizetype stride = std::max<qsizetype>(
              1, (static_cast<qsizetype>(pathVertices.size()) +
                  kMaxPreviewVertices - 1) / kMaxPreviewVertices);
          QVector<ArtifactTimelineTrackPainterView::TrackClipVisual::ShapePathVertexPreview>
              sampledVertices;
          sampledVertices.reserve(static_cast<qsizetype>(kMaxPreviewVertices));
          double minX = std::numeric_limits<double>::infinity();
          double minY = std::numeric_limits<double>::infinity();
          double maxX = -std::numeric_limits<double>::infinity();
          double maxY = -std::numeric_limits<double>::infinity();
          const auto includePoint = [&](const QPointF& point) {
            if (!std::isfinite(point.x()) || !std::isfinite(point.y())) {
              return;
            }
            minX = std::min(minX, point.x());
            minY = std::min(minY, point.y());
            maxX = std::max(maxX, point.x());
            maxY = std::max(maxY, point.y());
          };
          for (qsizetype index = 0;
               index < static_cast<qsizetype>(pathVertices.size()) &&
               sampledVertices.size() < kMaxPreviewVertices;
               index += stride) {
            const auto& vertex = pathVertices[static_cast<size_t>(index)];
            const QPointF inHandle = vertex.pos + vertex.inTangent;
            const QPointF outHandle = vertex.pos + vertex.outTangent;
            sampledVertices.push_back({vertex.pos, inHandle, outHandle});
            includePoint(vertex.pos);
            includePoint(inHandle);
            includePoint(outHandle);
          }
          if (sampledVertices.size() >= 3 && std::isfinite(minX) &&
              std::isfinite(minY) && std::isfinite(maxX) &&
              std::isfinite(maxY)) {
            const double rangeX = std::max(1.0e-6, maxX - minX);
            const double rangeY = std::max(1.0e-6, maxY - minY);
            constexpr double kPreviewWidth = 0.78;
            constexpr double kPreviewHeight = 0.58;
            const double scale = std::min(kPreviewWidth / rangeX,
                                          kPreviewHeight / rangeY);
            const double offsetX = (1.0 - rangeX * scale) * 0.5;
            const double offsetY = (1.0 - rangeY * scale) * 0.5;
            const auto normalize = [&](const QPointF& point) {
              return QPointF(
                  offsetX + (point.x() - minX) * scale,
                  offsetY + (maxY - point.y()) * scale);
            };
            for (auto& vertex : sampledVertices) {
              vertex.anchor = normalize(vertex.anchor);
              vertex.inHandle = normalize(vertex.inHandle);
              vertex.outHandle = normalize(vertex.outHandle);
            }
            visual.shapePathVertices = std::move(sampledVertices);
            visual.shapePathClosed = shapeLayer->customPathClosed();
          }
        }
      } else if (const auto imageLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactImageLayer>(layer)) {
        const bool imageSequence = imageLayer->isImageSequence();
        const QString kind = imageSequence
            ? QStringLiteral("Image Sequence")
            : QStringLiteral("Still Image");
        const QString sourcePath = imageLayer->sourcePath().trimmed();
        QString thumbnailPath = sourcePath;
        qint64 sequenceFrameIndex = -1;
        const QString sourceState = sourcePath.isEmpty()
            ? QStringLiteral("Embedded")
            : QStringLiteral("Linked");
        visual.title = QStringLiteral("%1 · %2 · %3")
                           .arg(layer->layerName(), kind, sourceState);
        if (imageSequence) {
          const QStringList framePaths = imageLayer->sequenceFramePaths();
          sequenceFrameIndex = imageLayer->sequenceCachedFrameIndex();
          if (sequenceFrameIndex >= 0 && sequenceFrameIndex < framePaths.size()) {
            thumbnailPath = framePaths.at(static_cast<qsizetype>(sequenceFrameIndex));
          } else {
            thumbnailPath.clear();
          }
          const bool hasMissingFrame = std::any_of(
              framePaths.cbegin(), framePaths.cend(),
              [](const QString& framePath) { return !QFileInfo::exists(framePath); });
          if (hasMissingFrame) {
            visual.sourceState =
                ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::SequenceGap;
          }
        } else if (!sourcePath.isEmpty() && !QFileInfo::exists(sourcePath)) {
          visual.sourceState =
              ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Missing;
        }
        if (!thumbnailPath.isEmpty()) {
          const QString canonicalPath = QFileInfo(thumbnailPath).canonicalFilePath();
          const QString thumbnailKey =
              QStringLiteral("image|%1|%2|%3")
                  .arg(canonicalPath)
                  .arg(static_cast<qulonglong>(imageLayer->sourceVersion()))
                  .arg(sequenceFrameIndex);
          const auto cachedThumbnails =
              impl_->sourceThumbnailCache_.constFind(thumbnailKey);
          if (cachedThumbnails != impl_->sourceThumbnailCache_.cend()) {
            if (!cachedThumbnails->isEmpty()) {
              visual.imageThumbnail = cachedThumbnails->front();
            }
          } else if (!impl_->sourceThumbnailFuture_.isValid() &&
                     QFileInfo::exists(thumbnailPath)) {
            const auto& tops = impl_->painterTrackView_->trackTopsView();
            const double verticalOffset =
                impl_->painterTrackView_->verticalOffset();
            const int viewportHeight = impl_->painterTrackView_->height();
            const int trackTop = tops.value(rowIndex, -1);
            const int trackHeight =
                impl_->painterTrackView_->trackHeight(rowIndex);
            const double ppf =
                std::max(0.001, impl_->painterTrackView_->pixelsPerFrame());
            const double clipLeft = visual.startFrame * ppf -
                impl_->painterTrackView_->horizontalOffset();
            const double clipRight = clipLeft + visual.durationFrame * ppf;
            const bool rowVisible = trackTop >= 0 &&
                trackTop + trackHeight - verticalOffset >= 0.0 &&
                trackTop - verticalOffset <= viewportHeight;
            if (rowVisible && clipRight >= 0.0 &&
                clipLeft <= impl_->painterTrackView_->width()) {
              const QString jobSourcePath = thumbnailPath;
              impl_->sourceThumbnailActiveKey_ = thumbnailKey;
              impl_->sourceThumbnailFuture_ = QtConcurrent::run(
                  [jobSourcePath]() {
                    QImageReader reader(jobSourcePath);
                    reader.setAutoTransform(true);
                    const QSize sourceSize = reader.size();
                    if (sourceSize.isValid()) {
                      reader.setScaledSize(sourceSize.scaled(
                          QSize(160, 90), Qt::KeepAspectRatio));
                    }
                    QImage image = reader.read();
                    if (!image.isNull() &&
                        (image.width() > 160 || image.height() > 90)) {
                      image = image.scaled(QSize(160, 90),
                                           Qt::KeepAspectRatio,
                                           Qt::SmoothTransformation);
                    }
                    QVector<QImage> images;
                    images.push_back(std::move(image));
                    return images;
                  });
              if (!impl_->sourceThumbnailPollQueued_) {
                impl_->sourceThumbnailPollQueued_ = true;
                QTimer::singleShot(80, this, [this]() {
                  if (!impl_) {
                    return;
                  }
                  impl_->sourceThumbnailPollQueued_ = false;
                  refreshTracks();
                });
              }
            }
          }
        } else if (!imageSequence && sourcePath.isEmpty() &&
                   imageLayer->hasCurrentFrameBuffer()) {
          const QString thumbnailKey =
              QStringLiteral("image|embedded|%1|%2")
                  .arg(row.layerId.toString())
                  .arg(static_cast<qulonglong>(imageLayer->sourceVersion()));
          const auto cachedThumbnails =
              impl_->sourceThumbnailCache_.constFind(thumbnailKey);
          if (cachedThumbnails != impl_->sourceThumbnailCache_.cend()) {
            if (!cachedThumbnails->isEmpty()) {
              visual.imageThumbnail = cachedThumbnails->front();
            }
          } else if (!impl_->sourceThumbnailFuture_.isValid()) {
            const auto& tops = impl_->painterTrackView_->trackTopsView();
            const double verticalOffset =
                impl_->painterTrackView_->verticalOffset();
            const int viewportHeight = impl_->painterTrackView_->height();
            const int trackTop = tops.value(rowIndex, -1);
            const int trackHeight =
                impl_->painterTrackView_->trackHeight(rowIndex);
            const double ppf =
                std::max(0.001, impl_->painterTrackView_->pixelsPerFrame());
            const double clipLeft = visual.startFrame * ppf -
                impl_->painterTrackView_->horizontalOffset();
            const double clipRight = clipLeft + visual.durationFrame * ppf;
            const bool rowVisible = trackTop >= 0 &&
                trackTop + trackHeight - verticalOffset >= 0.0 &&
                trackTop - verticalOffset <= viewportHeight;
            if (rowVisible && clipRight >= 0.0 &&
                clipLeft <= impl_->painterTrackView_->width()) {
              impl_->sourceThumbnailActiveKey_ = thumbnailKey;
              impl_->sourceThumbnailFuture_ = QtConcurrent::run(
                  [imageLayer]() {
                    QVector<QImage> images;
                    images.push_back(imageLayer->getThumbnail(160, 90));
                    return images;
                  });
              if (!impl_->sourceThumbnailPollQueued_) {
                impl_->sourceThumbnailPollQueued_ = true;
                QTimer::singleShot(80, this, [this]() {
                  if (!impl_) {
                    return;
                  }
                  impl_->sourceThumbnailPollQueued_ = false;
                  refreshTracks();
                });
              }
            }
          }
        }
      } else if (const auto particleLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactParticleLayer>(layer)) {
        QString billboardLabel;
        switch (particleLayer->renderSettings().billboardMode) {
        case ParticleRenderSettings::BillboardMode::None:
          billboardLabel = QStringLiteral("No Billboard");
          break;
        case ParticleRenderSettings::BillboardMode::ScreenAligned:
          billboardLabel = QStringLiteral("Screen Billboard");
          break;
        case ParticleRenderSettings::BillboardMode::ViewPlane:
          billboardLabel = QStringLiteral("View Billboard");
          break;
        case ParticleRenderSettings::BillboardMode::VelocityAligned:
          billboardLabel = QStringLiteral("Velocity Billboard");
          break;
        }
        const QString presetName = particleLayer->presetName();
        const QString presetLabel = presetName.compare(
                QStringLiteral("Custom"), Qt::CaseInsensitive) == 0
            ? QString()
            : QStringLiteral(" · %1").arg(presetName);
        visual.title = QStringLiteral("%1 · Particle · %2 · emitters:%3 · %4%5")
                           .arg(layer->layerName())
                           .arg(particleLayer->isPlaying()
                                    ? QStringLiteral("Playing")
                                    : QStringLiteral("Paused"))
                           .arg(particleLayer->emitterCount())
                           .arg(billboardLabel, presetLabel);
      } else if (ArtifactCore::dynamicPointerCast<ArtifactFormParticleLayer>(layer)) {
        visual.title = QStringLiteral("%1 · Form Particle")
                           .arg(layer->layerName());
      } else if (const auto modelLayer =
                     ArtifactCore::dynamicPointerCast<Artifact3DLayer>(layer)) {
        const auto &mesh = modelLayer->mesh();
        const QString sourceState = modelLayer->sourcePath().trimmed().isEmpty()
            ? QStringLiteral("Primitive")
            : QStringLiteral("Model");
        visual.title = QStringLiteral("%1 · 3D %2 · V:%3 P:%4")
                           .arg(layer->layerName(), sourceState)
                           .arg(mesh.vertexCount())
                           .arg(mesh.polygonCount());
      } else if (const auto cameraLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactCameraLayer>(layer)) {
        const QString projection = cameraLayer->projectionMode() == ProjectionMode::Orthographic
            ? QStringLiteral("Orthographic")
            : QStringLiteral("Perspective");
        visual.title = QStringLiteral("%1 · Camera · %2%3")
                           .arg(layer->layerName(), projection,
                                cameraLayer->isActiveCamera()
                                    ? QStringLiteral(" · Active")
                                    : QString());
      } else if (const auto videoLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
        visual.kind = ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Video;
        const auto &streamInfo = videoLayer->streamInfo();
        const QString sourcePath = videoLayer->sourcePath().trimmed();
        const QString sourceState = videoLayer->isLoaded()
            ? QStringLiteral("Loaded")
            : QStringLiteral("Source unavailable");
        const QString dimensions = streamInfo.width > 0 && streamInfo.height > 0
            ? QStringLiteral(" · %1×%2").arg(streamInfo.width).arg(streamInfo.height)
            : QString();
        visual.title = QStringLiteral("%1 · %2%3")
                           .arg(layer->layerName(), sourceState, dimensions);
        visual.audioMuted = videoLayer->isAudioMuted();
        visual.videoHasAudio = videoLayer->hasAudio();
        if (!sourcePath.isEmpty()) {
          if (!QFileInfo::exists(sourcePath)) {
            visual.sourceState =
                ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Missing;
          } else if (videoLayer->hasProxy()) {
            visual.sourceState =
                ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Proxy;
          } else if (!videoLayer->isLoaded()) {
            visual.sourceState =
                ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Unreadable;
          }
        }
      }
      const qint64 inPointFrame = layer->inPoint().framePosition();
      const qint64 startTimeFrame = layer->startTime().framePosition();
      if (visual.kind ==
          ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Video) {
        if (const auto videoLayer =
                ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
          const double mappedSourceStart = videoLayer->hasSourceTimeMapping()
              ? videoLayer->getSourceFrameAtCompFrame(inPointFrame)
              : static_cast<double>(startTimeFrame);
          visual.videoSourceStartFrame = static_cast<qint64>(std::llround(
              std::max(0.0, std::isfinite(mappedSourceStart)
                                ? mappedSourceStart
                                : static_cast<double>(startTimeFrame))));
          if (!videoLayer->sourceAssetId().isNull()) {
            visual.videoSourceIdentity = videoLayer->isSourceIdentityLocalized()
                ? ArtifactTimelineTrackPainterView::TrackClipVisual::VideoSourceIdentity::Localized
                : ArtifactTimelineTrackPainterView::TrackClipVisual::VideoSourceIdentity::Shared;
          }
          const QString identityLabel =
              visual.videoSourceIdentity ==
                      ArtifactTimelineTrackPainterView::TrackClipVisual::VideoSourceIdentity::Localized
                  ? QStringLiteral("Localized")
                  : (visual.videoSourceIdentity ==
                             ArtifactTimelineTrackPainterView::TrackClipVisual::VideoSourceIdentity::Shared
                         ? QStringLiteral("Shared Source")
                         : QStringLiteral("Unlinked"));
          visual.title += QStringLiteral(" · Src F%1 · %2")
                              .arg(visual.videoSourceStartFrame)
                              .arg(identityLabel);
        }
      }
      std::optional<double> sourceDurationFrames;
      if (audioLayer && audioLayer->duration() > 0.0) {
        sourceDurationFrames =
            std::max(1.0, std::round(audioLayer->duration() * compositionFps));
      } else if (const auto videoLayer =
                     ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
        const auto &streamInfo = videoLayer->streamInfo();
        if (streamInfo.frameCount > 0) {
          sourceDurationFrames = static_cast<double>(streamInfo.frameCount);
        } else if (streamInfo.duration > 0.0) {
          sourceDurationFrames =
              std::max(1.0, std::round(streamInfo.duration * compositionFps));
        }
      }
      if (sourceDurationFrames && *sourceDurationFrames > 1.0) {
        visual.trimMinStartFrame =
            std::max(0.0, static_cast<double>(inPointFrame - startTimeFrame));
        visual.trimMaxEndFrame =
            std::max(visual.trimMinStartFrame + 1.0,
                     visual.trimMinStartFrame + *sourceDurationFrames);
        visual.hasTrimSourceRange =
            visual.trimMinStartFrame < visual.startFrame - 0.0001 ||
            visual.trimMaxEndFrame >
                (visual.startFrame + visual.durationFrame + 0.0001);
      }
      if (visual.kind ==
          ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Video) {
        const auto videoLayer =
            ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
        if (videoLayer) {
          const QString sourcePath = videoLayer->sourcePath().trimmed();
          const double sourceRate = videoLayer->streamInfo().frameRate > 0.0
              ? videoLayer->streamInfo().frameRate
              : compositionFps;
          std::array<qint64, 5> timestampsMs{};
          for (int sample = 0; sample < 5; ++sample) {
            const double fraction = static_cast<double>(sample) / 4.0;
            const qint64 compositionFrame = static_cast<qint64>(std::llround(
                visual.startFrame + fraction *
                    std::max(0.0, visual.durationFrame - 1.0)));
            const double sourceFrame = videoLayer->hasSourceTimeMapping()
                ? videoLayer->getSourceFrameAtCompFrame(compositionFrame)
                : static_cast<double>(compositionFrame - videoLayer->inPoint() +
                                      startTimeFrame);
            const double nonNegativeSourceFrame =
                std::max(0.0, std::isfinite(sourceFrame)
                                  ? sourceFrame
                                  : static_cast<double>(compositionFrame -
                                      videoLayer->inPoint() + startTimeFrame));
            timestampsMs[static_cast<size_t>(sample)] = static_cast<qint64>(
                std::llround(nonNegativeSourceFrame / sourceRate * 1000.0));
          }
          QString thumbnailKey =
              QStringLiteral("%1|%2")
                  .arg(QFileInfo(sourcePath).canonicalFilePath())
                  .arg(static_cast<qulonglong>(videoLayer->sourceVersion()));
          for (const qint64 timestampMs : timestampsMs) {
            thumbnailKey += QLatin1Char('|');
            thumbnailKey += QString::number(timestampMs);
          }
          const auto cachedThumbnails =
              impl_->sourceThumbnailCache_.constFind(thumbnailKey);
          if (cachedThumbnails != impl_->sourceThumbnailCache_.cend()) {
            visual.videoThumbnails = *cachedThumbnails;
          } else if (!impl_->sourceThumbnailFuture_.isValid() &&
                     !sourcePath.isEmpty() && videoLayer->isLoaded() &&
                     QFileInfo::exists(sourcePath) && compositionFps > 0.0) {
            const auto& tops = impl_->painterTrackView_->trackTopsView();
            const double verticalOffset =
                impl_->painterTrackView_->verticalOffset();
            const int viewportHeight = impl_->painterTrackView_->height();
            const int trackTop = tops.value(rowIndex, -1);
            const int trackHeight =
                impl_->painterTrackView_->trackHeight(rowIndex);
            const double ppf =
                std::max(0.001, impl_->painterTrackView_->pixelsPerFrame());
            const double clipLeft = visual.startFrame * ppf -
                impl_->painterTrackView_->horizontalOffset();
            const double clipRight = clipLeft + visual.durationFrame * ppf;
            const bool rowVisible = trackTop >= 0 &&
                trackTop + trackHeight - verticalOffset >= 0.0 &&
                trackTop - verticalOffset <= viewportHeight;
            if (rowVisible && clipRight >= 0.0 &&
                clipLeft <= impl_->painterTrackView_->width()) {
              const QString jobSourcePath = sourcePath;
              impl_->sourceThumbnailActiveKey_ = thumbnailKey;
              impl_->sourceThumbnailFuture_ = QtConcurrent::run(
                  [jobSourcePath, timestampsMs]() {
                    ArtifactCore::FFmpegThumbnailExtractor extractor;
                    QVector<QImage> images;
                    images.reserve(static_cast<qsizetype>(timestampsMs.size()));
                    for (const qint64 timestampMs : timestampsMs) {
                      QImage image = extractor.extractThumbnailAtTimestamp(
                          jobSourcePath, timestampMs);
                      if (!image.isNull()) {
                        image = image.scaled(QSize(160, 90),
                                             Qt::KeepAspectRatio,
                                             Qt::SmoothTransformation);
                      }
                      images.push_back(std::move(image));
                    }
                    return images;
                  });
              if (!impl_->sourceThumbnailPollQueued_) {
                impl_->sourceThumbnailPollQueued_ = true;
                QTimer::singleShot(80, this, [this]() {
                  if (!impl_) {
                    return;
                  }
                  impl_->sourceThumbnailPollQueued_ = false;
                  refreshTracks();
                });
              }
            }
          }
        }
      }
      painterClips.push_back(std::move(visual));
    }
  }

  if (composition && impl_->painterTrackView_) {
    const auto compositionLayers = composition->allLayer();
    for (const auto& transition : composition->timelineTransitions()) {
      if (!transition.enabled || transition.range.duration() <= 0) continue;
      int sourceTrackIndex = -1;
      QVector<LayerID> sourceLayerIds;
      const auto sourceA = composition->resolveTimelineTransitionSource(
          transition, true);
      const auto sourceB = composition->resolveTimelineTransitionSource(
          transition, false);
      if (sourceA) sourceLayerIds.push_back(sourceA->id());
      if (sourceB && (!sourceA || sourceB->id() != sourceA->id())) {
        sourceLayerIds.push_back(sourceB->id());
      }
      if (sourceA) {
        for (int rowIndex = 0; rowIndex < visibleRows.size(); ++rowIndex) {
          const auto& row = visibleRows[rowIndex];
          if (row.kind == TimelineRowKind::Layer && row.layerId == sourceA->id()) {
            sourceTrackIndex = rowIndex;
            break;
          }
        }
      }
      if (sourceTrackIndex < 0) continue;
      ArtifactTimelineTrackPainterView::TrackClipVisual visual;
      visual.clipId = transition.id;
      visual.trackIndex = sourceTrackIndex;
      visual.startFrame = static_cast<double>(transition.range.start());
      visual.durationFrame = static_cast<double>(transition.range.frameCount());
      visual.trimMinStartFrame = visual.startFrame;
      visual.trimMaxEndFrame = visual.startFrame + visual.durationFrame;
      const QString sourceBName = sourceB ? sourceB->layerName()
                                          : transition.rightClipName;
      visual.title = QStringLiteral("%1 → %2")
                         .arg(transition.kind, sourceBName);
      visual.fillColor = QColor(245, 174, 32);
      visual.kind = ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Transition;
      visual.transitionSourceLayerIds = std::move(sourceLayerIds);
      visual.selected = transition.id == impl_->selectedTimelineTransitionId_;
      painterClips.push_back(std::move(visual));
    }
  }

  if (impl_->painterTrackView_) {
    const double durationFrames = composition
        ? static_cast<double>(composition->frameRange().duration())
        : static_cast<double>(kDefaultTimelineFrames);
    impl_->painterTrackView_->setDurationFrames(
        std::max(1.0, durationFrames));
    syncPlayheadOverlay();
    impl_->painterTrackView_->setClips(painterClips);
    const double syncedOffset = impl_->layerTimelinePanel_
        ? impl_->layerTimelinePanel_->verticalOffset()
        : impl_->painterTrackView_->verticalOffset();
    syncTimelineVerticalOffset(syncedOffset);
    syncPainterSelectionState();
  }
  if (audioTrackCount > 0) {
    const QString waveformSummary = QStringLiteral("Audio waveform preview: %1/%2 clips ready%3")
                                        .arg(waveformReadyCount)
                                        .arg(audioTrackCount)
                                        .arg(firstWaveformPreview.isEmpty()
                                                 ? QString()
                                                 : QStringLiteral(" | %1").arg(firstWaveformPreview));
    if (waveformSummary != impl_->audioWaveformSummary_) {
      impl_->audioWaveformSummary_ = waveformSummary;
      timelineDebugMessage(waveformSummary);
    }
  } else if (!impl_->audioWaveformSummary_.isEmpty()) {
    impl_->audioWaveformSummary_.clear();
    timelineDebugMessage(QStringLiteral("Audio waveform preview: none"));
  }
  if (impl_->curveEditor_ && impl_->graphEditorVisible_) {
    refreshCurveEditorTracks();
  }
  updateKeyframeState();
}

void ArtifactTimelineWidget::setLayerNameEditable(bool enabled) {
  if (impl_->layerTimelinePanel_) {
    impl_->layerTimelinePanel_->setLayerNameEditable(enabled);
  }
}

bool ArtifactTimelineWidget::isLayerNameEditable() const {
  return impl_->layerTimelinePanel_ ? impl_->layerTimelinePanel_->isLayerNameEditable() : false;
}

void ArtifactTimelineWidget::paintEvent(QPaintEvent *event) {
  Q_UNUSED(event);

  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, false);

  const QRect bounds = rect();
  const auto& theme = ArtifactCore::currentDCCTheme();
  const QColor base(theme.backgroundColor);
  const QColor border(theme.borderColor);
  const QColor topShade(theme.secondaryBackgroundColor);

  painter.fillRect(bounds, base);

  // Provide a subtle shell so the timeline reads as one owner-drawn surface.
  painter.setPen(QPen(border, 1));
  painter.drawRect(bounds.adjusted(0, 0, -1, -1));

  QColor accent = topShade;
  accent.setAlpha(32);
  painter.fillRect(QRect(bounds.left(), bounds.top(), bounds.width(), 1),
                   accent);
}

void ArtifactTimelineWidget::focusInEvent(QFocusEvent* event) {
  QWidget::focusInEvent(event);
  if (auto* input = ArtifactCore::InputOperator::instance()) {
    input->setActiveContext(QStringLiteral("Workspace.Timeline"));
    if (auto* playbackKeyMap = input->getKeyMap(QStringLiteral("Playback"))) {
      input->registerWidgetKeyMap(this, playbackKeyMap);
    }
  }
}

void ArtifactTimelineWidget::focusOutEvent(QFocusEvent* event) {
  QWidget::focusOutEvent(event);
  if (auto* input = ArtifactCore::InputOperator::instance()) {
    input->unregisterWidgetKeyMap(this);
    if (input->activeContext() == QStringLiteral("Workspace.Timeline")) {
      input->setActiveContext(QStringLiteral("Global"));
    }
  }
}

void ArtifactTimelineWidget::mousePressEvent(QMouseEvent *event) {
  if (impl_ && impl_->painterTrackView_ && event &&
      event->button() == Qt::LeftButton) {
    impl_->painterTrackView_->setFocus(Qt::MouseFocusReason);
  }
  QWidget::mousePressEvent(event);
}

void ArtifactTimelineWidget::mouseMoveEvent(QMouseEvent *event) {
  QWidget::mouseMoveEvent(event);
}

void ArtifactTimelineWidget::wheelEvent(QWheelEvent *event) {
  // ホイールでシーク (Ctrl+ホイールで ±10)
  const int delta = event->angleDelta().y();
  if (delta == 0) { event->ignore(); return; }

  const int step = (event->modifiers() & Qt::ControlModifier) ? 10 : 1;
  const int direction = (delta > 0) ? 1 : -1;
  const int frameDelta = direction * step;

  if (impl_ && impl_->painterTrackView_) {
    double newPos = impl_->painterTrackView_->currentFrame() + frameDelta;
    impl_->painterTrackView_->setCurrentFrame(std::max(0.0, newPos));
    syncPlayheadOverlay();
    ArtifactCore::globalEventBus().publish<TimelineSeekRequestedEvent>(
        TimelineSeekRequestedEvent{std::clamp(
            newPos, 0.0,
            std::max(0.0, impl_->painterTrackView_->durationFrames() - 1.0))});
  }
  event->accept();
}

void ArtifactTimelineWidget::syncWorkAreaFromCurrentComposition() {
  if (!impl_ || !impl_->workArea_) {
    return;
  }

  const auto comp = safeCompositionLookup(impl_->compositionId_);
  const double totalFrames = static_cast<double>(
      timelineCompositionFrameCount(comp, kDefaultTimelineFrames));
  const double fps = comp ? timelineFrameRateFallback(comp) : 30.0;
  const FrameRange workArea =
      comp ? comp->workAreaRange()
           : FrameRange(0, static_cast<int64_t>(totalFrames));
  const double startNorm =
      std::clamp(static_cast<double>(workArea.start()) / totalFrames, 0.0, 1.0);
  const double endNorm =
      std::clamp(static_cast<double>(workArea.end()) / totalFrames, startNorm, 1.0);
  QSignalBlocker blocker(impl_->workArea_);
  impl_->workArea_->setStart(static_cast<float>(startNorm));
  impl_->workArea_->setEnd(static_cast<float>(endNorm));
  impl_->workArea_->setTotalFrames(static_cast<float>(totalFrames));
  impl_->workArea_->setFrameRate(fps);
}

void ArtifactTimelineWidget::keyPressEvent(QKeyEvent *event) {
  const auto &shortcuts = ArtifactCore::ShortcutBindings::instance();
  const auto zoomTimelineBy = [this](const double scale) {
    if (!impl_ || !impl_->painterTrackView_) {
      return false;
    }
    const double oldPpf =
        std::max<double>(0.001, static_cast<double>(impl_->painterTrackView_->pixelsPerFrame()));
    const double newPpf = std::clamp(oldPpf * scale, 0.05, 64.0);
    if (std::abs(newPpf - oldPpf) < 0.0001) {
      return false;
    }
    const double anchorX =
        static_cast<double>(std::max(1, impl_->painterTrackView_->width())) * 0.5;
    const double anchorFrame =
        (anchorX + impl_->painterTrackView_->horizontalOffset()) / oldPpf;
    impl_->painterTrackView_->setPixelsPerFrame(newPpf);
    syncTimelineHorizontalOffset(anchorFrame * newPpf - anchorX);
    zoomLevelChanged(newPpf * 100.0);
    return true;
  };
  const auto resetTimelineZoom = [this, &zoomTimelineBy]() {
    if (!impl_ || !impl_->painterTrackView_) {
      return false;
    }
    const double currentPpf =
        std::max<double>(0.001, static_cast<double>(impl_->painterTrackView_->pixelsPerFrame()));
    return zoomTimelineBy(2.0 / currentPpf);
  };
  const auto toggleCurveEditor = [this]() {
    if (!impl_) {
      return false;
    }
    toggleGraphEditorMode(!impl_->graphEditorVisible_, Qt::ShortcutFocusReason);
    return true;
  };
  const auto toggleGraphMode = [this]() {
    if (!impl_) {
      return false;
    }
    if (impl_->curveEditorGraphMode_ == CurveEditorGraphMode::Speed) {
      showValueGraph();
    } else {
      showSpeedGraph();
    }
    return true;
  };
  const auto applyInterpolation = [this](const ArtifactCore::InterpolationType interpolation) {
    if (!impl_) {
      return false;
    }
    applyInterpolationToSelectedKeyframes(interpolation);
    return true;
  };
  if (shortcuts.matches(event, ArtifactCore::ShortcutId::Undo)) {
    if (auto *mgr = UndoManager::instance()) {
      mgr->undo();
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::Redo)) {
    if (auto *mgr = UndoManager::instance()) {
      mgr->redo();
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineToggleCurveEditor)) {
    if (toggleCurveEditor()) {
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineToggleGraphMode)) {
    if (toggleGraphMode()) {
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineEaseIn)) {
    if (applyInterpolation(ArtifactCore::InterpolationType::EaseIn)) {
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineEaseOut)) {
    if (applyInterpolation(ArtifactCore::InterpolationType::EaseOut)) {
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineEaseInOut)) {
    if (applyInterpolation(ArtifactCore::InterpolationType::EaseInOut)) {
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineSelectionTool)) {
    if (auto *app = ArtifactApplicationManager::instance()) {
      app->toolManager()->setActiveTool(ToolType::Selection);
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineHandTool)) {
    if (auto *app = ArtifactApplicationManager::instance()) {
      app->toolManager()->setActiveTool(ToolType::Hand);
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineZoomTool)) {
    if (auto *app = ArtifactApplicationManager::instance()) {
      app->toolManager()->setActiveTool(ToolType::Zoom);
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineRotateTool)) {
    if (auto *app = ArtifactApplicationManager::instance()) {
      app->toolManager()->setActiveTool(ToolType::Rotation);
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineSlideTool)) {
    if (auto *app = ArtifactApplicationManager::instance()) {
      app->toolManager()->setActiveTool(ToolType::Slide);
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineAddMarker)) {
    if (auto *svc = ArtifactPlaybackService::instance()) {
      svc->addMarkerAtCurrentFrame();
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineNextMarker)) {
    if (auto *svc = ArtifactPlaybackService::instance()) {
      svc->goToNextMarker();
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelinePreviousMarker)) {
    if (auto *svc = ArtifactPlaybackService::instance()) {
      svc->goToPreviousMarker();
      event->accept();
      return;
    }
  }
  if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineZoomIn)) {
    if (zoomTimelineBy(1.12)) {
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineZoomOut)) {
    if (zoomTimelineBy(1.0 / 1.12)) {
      event->accept();
      return;
    }
  } else if (shortcuts.matches(event, ArtifactCore::ShortcutId::TimelineZoomReset)) {
    if (resetTimelineZoom()) {
      event->accept();
      return;
    }
  }

  auto deleteSelectedLayersFromTimeline = [this]() -> bool {
    auto *service = ArtifactProjectService::instance();
    auto *selection = ArtifactApplicationManager::instance()
                          ? ArtifactApplicationManager::instance()->layerSelectionManager()
                          : nullptr;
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
      confirmed = QMessageBox::question(this, QStringLiteral("Delete Layer"),
                                        message, QMessageBox::Yes | QMessageBox::No,
                                        QMessageBox::No) == QMessageBox::Yes;
    } else {
      confirmed = QMessageBox::question(
                     this, QStringLiteral("Delete Layers"),
                     QStringLiteral("Delete %1 selected layers?")
                         .arg(layerIds.size()),
                     QMessageBox::Yes | QMessageBox::No, QMessageBox::No) ==
                 QMessageBox::Yes;
    }
    if (!confirmed) {
      return false;
    }

    if (auto *selectionManager = ArtifactApplicationManager::instance()
                                     ? ArtifactApplicationManager::instance()->layerSelectionManager()
                                     : nullptr) {
      selectionManager->clearSelection();
    }

    bool removed = false;
    for (const auto &layerId : layerIds) {
      removed = service->removeLayerFromComposition(comp->id(), layerId) || removed;
    }
    if (removed) {
      // Keep keyboard focus on the timeline after the selected rows are
      // destroyed; otherwise Backspace leaves focus on a deleted row/editor.
      setFocus(Qt::OtherFocusReason);
    }
    return removed;
  };

  if (event && !event->isAutoRepeat()) {
    const Qt::KeyboardModifiers modifiers = event->modifiers();
    if (event->key() == Qt::Key_Tab && impl_ && impl_->graphEditorVisible_ &&
        isGraphEditorFocusWidget(QApplication::focusWidget())) {
      advanceGraphEditorFocus(modifiers.testFlag(Qt::ShiftModifier));
      event->accept();
      return;
    }
  }

  if (shortcuts.matches(event, ArtifactCore::ShortcutId::LayerDeleteSelected) ||
      ((event->key() == Qt::Key_Delete ||
        event->key() == Qt::Key_Backspace) &&
       event->modifiers() == Qt::NoModifier)) {
    if (impl_ && impl_->layerTimelinePanel_ &&
        impl_->layerTimelinePanel_->deleteSelectedMask()) {
      event->accept();
      return;
    }
    auto *selection = ArtifactApplicationManager::instance()
                          ? ArtifactApplicationManager::instance()->layerSelectionManager()
                          : nullptr;
    const auto selectedLayers = selection ? selection->selectedLayers()
                                          : QSet<ArtifactAbstractLayerPtr>{};
    if (!selectedLayers.isEmpty()) {
      deleteSelectedLayersFromTimeline();
      event->accept();
      return;
    }
  }

  if (auto* input = ArtifactCore::InputOperator::instance()) {
    input->setActiveContext(QStringLiteral("Workspace.Timeline"));
    if (event && input->processKeyPress(this, event->key(), event->modifiers())) {
      event->accept();
      return;
    }
  }

  const ArtifactTimelineAction action = resolveTimelineAction(event);
  if (action != ArtifactTimelineAction::None && handleTimelineAction(action)) {
    event->accept();
    return;
  }

  if (event->key() == Qt::Key_X && (event->modifiers() & Qt::ControlModifier)) {
    if (impl_ && impl_->painterTrackView_) {
      const auto selectedMarkers = impl_->painterTrackView_->selectedKeyframeMarkers();
      const auto hoveredMarker = impl_->painterTrackView_->hoveredKeyframeMarker();
      if (!selectedMarkers.isEmpty() || hoveredMarker.trackIndex >= 0) {
        copySelectedKeyframes();
        if (impl_->painterTrackView_->deleteSelectedKeyframeMarkers()) {
          event->accept();
          return;
        }
        event->accept();
        return;
      }
    }
  }

  // J/K/L シャトル操作（Premiere互換: K+L=スロー, 連打=倍速）
  if (event->key() == Qt::Key_J || event->key() == Qt::Key_K || event->key() == Qt::Key_L) {
    if (auto *svc = ArtifactPlaybackService::instance()) {
      if (event->key() == Qt::Key_K) {
        svc->shuttleStop();
        if (!event->isAutoRepeat()) {
          impl_->shuttleKArmed_ = true;
          impl_->shuttleKTime_.restart();
        }
        impl_->shuttleLastKey_ = Qt::Key_K;
      } else if (event->key() == Qt::Key_L) {
        if (impl_->shuttleKArmed_ && impl_->shuttleKTime_.elapsed() < 300) {
          svc->setPlaybackSpeed(0.5f);
          svc->play();
        } else if (impl_->shuttleLastKey_ == Qt::Key_L &&
                   impl_->shuttleLastKeyTime_.elapsed() < 500) {
          svc->shuttleForward();
        } else {
          svc->setPlaybackSpeed(1.0f);
          svc->play();
        }
        impl_->shuttleKArmed_ = false;
        impl_->shuttleLastKey_ = Qt::Key_L;
        impl_->shuttleLastKeyTime_.restart();
      } else if (event->key() == Qt::Key_J) {
        if (impl_->shuttleKArmed_ && impl_->shuttleKTime_.elapsed() < 300) {
          svc->setPlaybackSpeed(-0.5f);
          svc->play();
        } else if (impl_->shuttleLastKey_ == Qt::Key_J &&
                   impl_->shuttleLastKeyTime_.elapsed() < 500) {
          svc->shuttleReverse();
        } else {
          svc->setPlaybackSpeed(-1.0f);
          svc->play();
        }
        impl_->shuttleKArmed_ = false;
        impl_->shuttleLastKey_ = Qt::Key_J;
        impl_->shuttleLastKeyTime_.restart();
      }
    }
    event->accept();
    return;
  }

  // I / O キーでワークエリアの IN / OUT を設定
  if (event->key() == Qt::Key_I || event->key() == Qt::Key_O) {
    if (auto *svc = ArtifactPlaybackService::instance()) {
      if (event->key() == Qt::Key_I) {
        svc->setWorkAreaStartAtCurrentFrame();
      } else if (event->key() == Qt::Key_O) {
        svc->setWorkAreaEndAtCurrentFrame();
      }
      event->accept();
      return;
    }
  }

  // 再生/一時停止
  if (shortcuts.matches(event, ArtifactCore::ShortcutId::PlaybackToggle)) {
    auto *actions = ArtifactCore::ActionManager::instance();
    if (actions &&
        actions->getAction(QStringLiteral("playback.play_pause"))) {
      actions->executeAction(QStringLiteral("playback.play_pause"));
    } else if (auto *active = ArtifactActiveContextService::instance()) {
      active->togglePlayPause();
    } else if (auto *svc = ArtifactPlaybackService::instance()) {
      svc->togglePlayPause();
    }
    event->accept();
    return;
  }

  // Home / End キーで最初/最後のフレームへ
  if (event->key() == Qt::Key_Home || event->key() == Qt::Key_End) {
    auto *svc = ArtifactProjectService::instance();
    auto comp = svc ? svc->currentComposition().lock() : nullptr;
    if (comp) {
      if (event->key() == Qt::Key_Home) {
        comp->goToStartFrame();
      } else if (event->key() == Qt::Key_End) {
        comp->goToEndFrame();
      }
      event->accept();
      return;
    }
  }

  // [ / ] キーでレイヤーの移動またはトリミング
  if (event->key() == Qt::Key_BracketLeft || event->key() == Qt::Key_BracketRight) {
    auto *svc = ArtifactProjectService::instance();
    auto comp = svc ? svc->currentComposition().lock() : nullptr;
    auto *selManager = ArtifactApplicationManager::instance()->layerSelectionManager();
    if (comp && selManager) {
      const int64_t currentFrame = static_cast<int64_t>(std::round(
          impl_->painterTrackView_ ? impl_->painterTrackView_->currentFrame()
                                   : impl_->currentFrame_));
      auto selectedLayers = selManager->selectedLayers();
      
      bool changed = false;
      const bool isAlt = event->modifiers() & Qt::AltModifier;
      const bool isShift = event->modifiers() & Qt::ShiftModifier;

      if (event->key() == Qt::Key_BracketRight && isAlt && isShift) {
        ArtifactAbstractLayerPtr rippleTarget = selManager->currentLayer();
        if (!rippleTarget && !selectedLayers.isEmpty()) {
          rippleTarget = *selectedLayers.begin();
        }
        if (rippleTarget) {
          const qint64 oldOut = rippleTarget->outPoint().framePosition();
          const auto rippleLayers =
              collectRippleLaterLayers(comp, rippleTarget->id(), oldOut);
          QVector<ArtifactAbstractLayerPtr> snapshotLayers;
          snapshotLayers.reserve(rippleLayers.size() + 1);
          snapshotLayers.push_back(rippleTarget);
          for (const auto& rippleLayer : rippleLayers) {
            snapshotLayers.push_back(rippleLayer);
          }

          const auto beforeSnapshots =
              captureTimelineLayerStateSnapshots(comp, snapshotLayers);
          if (auto* mgr = UndoManager::instance()) {
            changed = mgr->push(std::make_unique<RippleTrimOutCommand>(
                impl_->compositionId_, rippleTarget->id(), currentFrame,
                std::move(beforeSnapshots)));
          } else {
            changed = applyTimelineRippleTrimOut(
                impl_->compositionId_, rippleTarget->id().toString(),
                currentFrame);
          }
        }

        if (changed) {
          timelineDebugMessage(
              QStringLiteral("Ripple trimmed later layers at F%1")
                  .arg(currentFrame));
        }
        event->accept();
        return;
      }

      // Phase 2: Alt+Shift+[ で Ripple Trim In。
      // BracketLeft + Alt+Shift のとき、選択レイヤーの inPoint を詰めて後続を前に詰める。
      if (event->key() == Qt::Key_BracketLeft && isAlt && isShift) {
        ArtifactAbstractLayerPtr rippleTarget = selManager->currentLayer();
        if (!rippleTarget && !selectedLayers.isEmpty()) {
          rippleTarget = *selectedLayers.begin();
        }
        if (rippleTarget) {
          const qint64 oldIn = rippleTarget->inPoint().framePosition();
          const auto rippleLayers =
              collectRippleLaterLayers(comp, rippleTarget->id(), oldIn);
          QVector<ArtifactAbstractLayerPtr> snapshotLayers;
          snapshotLayers.reserve(rippleLayers.size() + 1);
          snapshotLayers.push_back(rippleTarget);
          for (const auto& rippleLayer : rippleLayers) {
            snapshotLayers.push_back(rippleLayer);
          }

          const auto beforeSnapshots =
              captureTimelineLayerStateSnapshots(comp, snapshotLayers);
          if (auto* mgr = UndoManager::instance()) {
            changed = mgr->push(std::make_unique<RippleTrimInCommand>(
                impl_->compositionId_, rippleTarget->id(), currentFrame,
                std::move(beforeSnapshots)));
          } else {
            changed = applyTimelineRippleTrimIn(
                impl_->compositionId_, rippleTarget->id().toString(),
                currentFrame);
          }
        }

        if (changed) {
          timelineDebugMessage(
              QStringLiteral("Ripple Trim In at F%1").arg(currentFrame));
        }
        event->accept();
        return;
      }

      // Phase 2: Alt+Shift+Delete/Backspace で Ripple Delete (Close Gap)。
      // target を 0 幅に潰して後続を詰める。レイヤー完全削除はしない。
      if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) &&
          isAlt && isShift) {
        ArtifactAbstractLayerPtr rippleTarget = selManager->currentLayer();
        if (!rippleTarget && !selectedLayers.isEmpty()) {
          rippleTarget = *selectedLayers.begin();
        }
        if (rippleTarget) {
          const qint64 oldIn = rippleTarget->inPoint().framePosition();
          const auto rippleLayers =
              collectRippleLaterLayers(comp, rippleTarget->id(), oldIn);
          QVector<ArtifactAbstractLayerPtr> snapshotLayers;
          snapshotLayers.reserve(rippleLayers.size() + 1);
          snapshotLayers.push_back(rippleTarget);
          for (const auto& rippleLayer : rippleLayers) {
            snapshotLayers.push_back(rippleLayer);
          }

          const auto beforeSnapshots =
              captureTimelineLayerStateSnapshots(comp, snapshotLayers);
          if (auto* mgr = UndoManager::instance()) {
            changed = mgr->push(std::make_unique<RippleDeleteCommand>(
                impl_->compositionId_, rippleTarget->id(),
                std::move(beforeSnapshots)));
          } else {
            changed = applyTimelineRippleDelete(
                impl_->compositionId_, rippleTarget->id().toString());
          }
        }

        if (changed) {
          timelineDebugMessage(
              QStringLiteral("Ripple Delete (Close Gap) at F%1")
                  .arg(currentFrame));
        }
        event->accept();
        return;
      }

      for (auto& layer : selectedLayers) {
        if (!layer) continue;

        if (event->key() == Qt::Key_BracketLeft) {
          if (isAlt) {
            // Alt + [ : Trim In (端を削る)
            changed |= applyTimelineLayerTrim(impl_->compositionId_, layer->id().toString(), currentFrame,
                                              layer->outPoint().framePosition() - currentFrame);
          } else {
            // [ : Move In (開始位置を移動)
            changed |= applyTimelineLayerMove(impl_->compositionId_, layer->id().toString(), currentFrame, 0.0);
          }
        } else if (event->key() == Qt::Key_BracketRight) {
          if (isAlt) {
            // Alt + ] : Trim Out
            changed |= applyTimelineLayerTrim(impl_->compositionId_, layer->id().toString(),
                                              layer->inPoint().framePosition(),
                                              currentFrame - layer->inPoint().framePosition());
          } else {
            // ] : Move Out (末尾を現在位置に合わせる)
            const int64_t duration = layer->outPoint().framePosition() - layer->inPoint().framePosition();
            changed |= applyTimelineLayerMove(impl_->compositionId_, layer->id().toString(),
                                              currentFrame - duration, 0.0);
          }
        }
      }

      if (changed) {
        // applyTimelineLayerMove / applyTimelineLayerRangeEdit の中で
        // layer->changed() が発火済みのため、ここでは何もしない。
        // svc->projectChanged() は廃止済み。
      }
      event->accept();
      return;
    }
  }

  // Slide keyboard shortcuts: Alt+←/→ move the whole clip while preserving its
  // source window. Keep this on the same undo surface as drag-based slide.
  if ((event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) &&
      (event->modifiers() & Qt::AltModifier) &&
      !(event->modifiers() & Qt::ControlModifier)) {
    auto *svc = ArtifactProjectService::instance();
    auto comp = svc ? svc->currentComposition().lock() : nullptr;
    auto *selManager = ArtifactApplicationManager::instance()->layerSelectionManager();
    if (comp && selManager) {
      const bool isShift = event->modifiers() & Qt::ShiftModifier;
      const int64_t step = isShift ? 10 : 1;
      const int64_t direction = (event->key() == Qt::Key_Right) ? 1 : -1;
      const int64_t delta = direction * step;
      auto selectedLayers = selManager->selectedLayers();
      if (selectedLayers.isEmpty()) {
        auto current = selManager->currentLayer();
        if (current) selectedLayers.insert(current);
      }

      QVector<ArtifactAbstractLayerPtr> layersVec;
      for (const auto& layer : selectedLayers) {
        if (layer && !layer->isTimingLocked()) layersVec.push_back(layer);
      }
      if (layersVec.isEmpty()) { event->accept(); return; }

      auto macro = std::make_unique<MacroUndoCommand>(
          QStringLiteral("Slide Clips"));
      int commandCount = 0;
      for (const auto& layer : layersVec) {
        if (!layer) {
          continue;
        }
        const QVector<ArtifactAbstractLayerPtr> singleLayer{layer};
        const auto beforeSnapshots =
            captureTimelineLayerStateSnapshots(comp, singleLayer);
        macro->addChild(std::make_unique<SlideClipCommand>(
            comp->id(), layer->id(),
            layer->inPoint().framePosition() + delta,
            beforeSnapshots));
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
      }
    }
    event->accept();
    return;
  }

  if (event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown) {
   if (event->modifiers() & Qt::ControlModifier) {
    if (event->key() == Qt::Key_PageUp) {
     jumpToKeyframeHit(-1);
    } else {
     jumpToKeyframeHit(+1);
    }
    event->accept();
    return;
   }
   if (auto *playback = ArtifactPlaybackService::instance()) {
     const int64_t delta = event->key() == Qt::Key_PageDown ? 10 : -10;
     const int64_t target = playback->currentFrame().framePosition() + delta;
     playback->goToFrame(FramePosition(target));
     event->accept();
     return;
   }
  }

  if (event->key() == Qt::Key_Comma || event->key() == Qt::Key_Period) {
    if (auto *svc = ArtifactPlaybackService::instance()) {
    if (event->key() == Qt::Key_Comma) {
     svc->goToPreviousFrame();
    } else {
     svc->goToNextFrame();
    }
    event->accept();
    return;
   }
  }

  QWidget::keyPressEvent(event);
}

bool ArtifactTimelineWidget::handleTimelineAction(const ArtifactTimelineAction action)
{
  switch (action) {
  case ArtifactTimelineAction::CopySelectedKeyframes:
    copySelectedKeyframes();
    return true;
  case ArtifactTimelineAction::PasteKeyframesAtPlayhead:
    pasteKeyframesAtPlayhead();
    return true;
  case ArtifactTimelineAction::SelectAllKeyframes:
    selectAllKeyframes();
    return true;
  case ArtifactTimelineAction::AddKeyframeAtPlayhead:
    addKeyframeAtPlayhead();
    return true;
  case ArtifactTimelineAction::RemoveKeyframeAtPlayhead:
    removeKeyframeAtPlayhead();
    return true;
  case ArtifactTimelineAction::JumpToFirstKeyframe:
    jumpToFirstKeyframe();
    return true;
  case ArtifactTimelineAction::JumpToLastKeyframe:
    jumpToLastKeyframe();
    return true;
  case ArtifactTimelineAction::JumpToNextKeyframe:
    jumpToKeyframeHit(+1);
    return true;
  case ArtifactTimelineAction::JumpToPreviousKeyframe:
    jumpToKeyframeHit(-1);
    return true;
  case ArtifactTimelineAction::None:
    return false;
  }
  return false;
}

void ArtifactTimelineWidget::keyReleaseEvent(QKeyEvent *event) {
  if (!event || event->isAutoRepeat()) {
    return;
  }

  if (event->key() == Qt::Key_J || event->key() == Qt::Key_L) {
    if (auto *svc = ArtifactPlaybackService::instance()) {
      svc->shuttleStop();
    }
    event->accept();
    return;
  }

  QWidget::keyReleaseEvent(event);
}
 void ArtifactTimelineWidget::onSearchTextChanged(const QString& text)
 {
  impl_->filterText_ = text;
  const QString trimmedText = text.trimmed();
  const QString lowerText = trimmedText.toLower();
  const bool transformPrefix = lowerText.startsWith(QStringLiteral("transform:"));
  const bool audioPrefix = lowerText.startsWith(QStringLiteral("audio:"));
  const bool effectPrefix = lowerText.startsWith(QStringLiteral("effect:"));
  const bool hasChannelPrefix = transformPrefix || audioPrefix || effectPrefix;
  const QString channelQuery = hasChannelPrefix
                                   ? trimmedText.mid(trimmedText.indexOf(QLatin1Char(':')) + 1).trimmed()
                                   : QString();
  const QString panelSearchText = hasChannelPrefix ? channelQuery : text;
  if (impl_->painterTrackView_) {
   using Filter = ArtifactTimelineTrackPainterView::PropertyChannelFilter;
   const auto filter = transformPrefix ? Filter::Transform
                       : audioPrefix ? Filter::Audio
                       : effectPrefix ? Filter::Effect
                       : Filter::All;
   impl_->painterTrackView_->setPropertyChannelFilter(filter);
   using PanelFilter = ArtifactLayerPanelWidget::PropertyChannelFilter;
   const auto panelFilter = transformPrefix ? PanelFilter::Transform
                           : audioPrefix ? PanelFilter::Audio
                           : effectPrefix ? PanelFilter::Effect
                           : PanelFilter::All;
   if (impl_->layerTimelinePanel_) {
    impl_->layerTimelinePanel_->setPropertyChannelFilter(panelFilter);
   }
  }
  if (impl_->layerTimelinePanel_) {
   impl_->layerTimelinePanel_->setFilterText(panelSearchText);
  }
  refreshTracks();
  refreshCurveEditorTracks();
  updateSearchState();
 }

 void ArtifactTimelineWidget::updateSearchState()
 {
  if (!impl_) {
   return;
  }

  impl_->searchResultLayerIds_.clear();
  impl_->searchResultIndex_ = -1;

  const QString query = impl_->filterText_.trimmed();
  if (!query.isEmpty() && impl_->layerTimelinePanel_) {
   const auto rows = impl_->layerTimelinePanel_->matchingTimelineRows();
   for (const auto& layerId : rows) {
    if (!layerId.isNil()) {
     impl_->searchResultLayerIds_.push_back(layerId);
    }
   }
   ArtifactAbstractLayerPtr currentLayer;
   if (auto *app = ArtifactApplicationManager::instance()) {
    if (auto *selection = app->layerSelectionManager()) {
     currentLayer = selection->currentLayer();
    }
   }
   if (currentLayer) {
    impl_->searchResultIndex_ = impl_->searchResultLayerIds_.indexOf(currentLayer->id());
   }
   if (impl_->searchStatusLabel_) {
    const int totalHits = impl_->searchResultLayerIds_.size();
    if (totalHits <= 0) {
      impl_->searchStatusLabel_->setText(QStringLiteral("0 hits"));
    } else if (impl_->searchResultIndex_ >= 0) {
      impl_->searchStatusLabel_->setText(
          QStringLiteral("Hit %1/%2").arg(impl_->searchResultIndex_ + 1).arg(totalHits));
    } else {
      impl_->searchStatusLabel_->setText(QStringLiteral("%1 hits").arg(totalHits));
    }
   }
  } else if (impl_->searchStatusLabel_) {
   impl_->searchStatusLabel_->clear();
  }

  updateKeyframeState();
 }

void ArtifactTimelineWidget::updateKeyframeState()
{
  if (!impl_ || !impl_->keyframeStatusLabel_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }

  ArtifactLayerSelectionManager *selectionManager = nullptr;
  if (auto *app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }

  ArtifactAbstractLayerPtr currentLayer;
  int selectedCount = 0;
  if (selectionManager) {
    currentLayer = selectionManager->currentLayer();
    selectedCount = static_cast<int>(selectionManager->selectedLayers().size());
  }
  const auto *appSettings = ArtifactCore::ArtifactAppSettings::instance();
  const bool autoKeyEnabled =
      appSettings ? appSettings->timelineAutoKeyEnabled() : false;
  const QString autoKeyScope =
      appSettings ? appSettings->timelineAutoKeyScopeText() : QStringLiteral("Global");

  const auto state = collectKeyframeNavigationState(
      composition, selectionManager,
      static_cast<qint64>(std::llround(std::max(0.0, impl_->currentFrame_))));
  const int selectedKeyframeCount =
      impl_->painterTrackView_
          ? static_cast<int>(
                impl_->painterTrackView_->selectedKeyframeMarkers().size())
          : 0;
  const auto selectedMarkers =
      impl_->painterTrackView_
          ? impl_->painterTrackView_->selectedKeyframeMarkers()
          : QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>{};
  const bool selectedArea =
      impl_->painterTrackView_ &&
      selectedMarkersFormFlatArea(impl_->painterTrackView_->keyframeMarkersView(),
                                  selectedMarkers);
  const auto hoveredMarker =
      impl_->painterTrackView_ ? impl_->painterTrackView_->hoveredKeyframeMarker()
                               : ArtifactTimelineTrackPainterView::KeyframeMarkerVisual{};
  const qint64 currentFrameValue =
      static_cast<qint64>(std::llround(std::max(0.0, impl_->currentFrame_)));
  QString summary = formatKeyframeNavigationText(state);
  summary += autoKeyEnabled
                 ? QStringLiteral(" | Auto-Key: On (%1)").arg(autoKeyScope)
                 : QStringLiteral(" | Auto-Key: Off");
  if (selectedKeyframeCount > 0) {
    summary += QStringLiteral(" | Selected keys: %1").arg(selectedKeyframeCount);
  }
  if (selectedArea) {
    summary += QStringLiteral(" | %1").arg(selectedAreaSummaryText(selectedMarkers));
  }
  if (hoveredMarker.trackIndex >= 0) {
    const QString hoveredText =
        formatHoveredKeyframeSummary(hoveredMarker, currentFrameValue);
    if (!hoveredText.isEmpty()) {
      summary += QStringLiteral(" | %1").arg(hoveredText);
    }
  }
  impl_->keyframeStatusLabel_->setVisible(impl_->modifiedPropertiesEmpty_);
  impl_->keyframeStatusLabel_->setText(impl_->modifiedPropertiesEmpty_
      ? tt("timeline.display_mode_modified_empty", "No modified properties visible")
      : summary);
  if (impl_->easingLabButton_) {
    const bool hasSelection =
        impl_->painterTrackView_ &&
        !impl_->painterTrackView_->selectedKeyframeMarkers().isEmpty();
    impl_->easingLabButton_->setVisible(hasSelection);
    impl_->easingLabButton_->setToolTip(
        selectedArea
            ? QStringLiteral("Open easing tools for the selected keyframe area endpoints.")
            : QStringLiteral("Open easing tools for the selected keyframes."));
  }
  if (impl_->keyframeEaseInButton_) {
    const bool hasSelection =
        impl_->painterTrackView_ &&
        !impl_->painterTrackView_->selectedKeyframeMarkers().isEmpty();
    impl_->keyframeEaseInButton_->setEnabled(hasSelection);
    impl_->keyframeEaseInButton_->setVisible(hasSelection);
    impl_->keyframeEaseInButton_->setToolTip(
        selectedArea
            ? QStringLiteral("Apply Ease In to the selected area endpoints.")
            : QStringLiteral("Apply Ease In to the selected keyframes."));
  }
  if (impl_->keyframeEaseOutButton_) {
    const bool hasSelection =
        impl_->painterTrackView_ &&
        !impl_->painterTrackView_->selectedKeyframeMarkers().isEmpty();
    impl_->keyframeEaseOutButton_->setEnabled(hasSelection);
    impl_->keyframeEaseOutButton_->setVisible(hasSelection);
    impl_->keyframeEaseOutButton_->setToolTip(
        selectedArea
            ? QStringLiteral("Apply Ease Out to the selected area endpoints.")
            : QStringLiteral("Apply Ease Out to the selected keyframes."));
  }
  if (impl_->keyframeEaseInOutButton_) {
    const bool hasSelection =
        impl_->painterTrackView_ &&
        !impl_->painterTrackView_->selectedKeyframeMarkers().isEmpty();
    impl_->keyframeEaseInOutButton_->setEnabled(hasSelection);
    impl_->keyframeEaseInOutButton_->setVisible(hasSelection);
    impl_->keyframeEaseInOutButton_->setToolTip(
        selectedArea
            ? QStringLiteral("Apply Ease In/Out to the selected area endpoints.")
            : QStringLiteral("Apply Ease In/Out to the selected keyframes."));
  }
  if (impl_->keyframeEaseCopyButton_) {
    const bool hasSelection =
        impl_->painterTrackView_ &&
        !impl_->painterTrackView_->selectedKeyframeMarkers().isEmpty();
    impl_->keyframeEaseCopyButton_->setEnabled(hasSelection);
    impl_->keyframeEaseCopyButton_->setVisible(hasSelection);
    impl_->keyframeEaseCopyButton_->setToolTip(
        selectedArea
            ? QStringLiteral("Copy easing from the selected area endpoints.")
            : QStringLiteral("Copy easing from the selected keyframes."));
  }
  if (impl_->keyframeEasePasteButton_) {
    const bool hasSelection =
        impl_->painterTrackView_ &&
        !impl_->painterTrackView_->selectedKeyframeMarkers().isEmpty();
    const bool hasClipboardEasing = ClipboardManager::instance().hasKeyframeEasingData();
    impl_->keyframeEasePasteButton_->setEnabled(hasSelection && hasClipboardEasing);
    impl_->keyframeEasePasteButton_->setVisible(hasSelection);
    impl_->keyframeEasePasteButton_->setToolTip(
        hasClipboardEasing
            ? (selectedArea
                   ? QStringLiteral("Paste easing to the selected area endpoints.")
                   : QStringLiteral("Paste easing to the selected keyframes."))
            : QStringLiteral("Copy easing first, then paste it onto selected keyframes."));
  }
  if (impl_->keyPatternButton_) {
    const bool hasPropertyContext = impl_->layerTimelinePanel_ &&
                                    !impl_->layerTimelinePanel_->currentPropertyPath().trimmed().isEmpty();
    const bool hasLayerSelection = selectedCount > 0 || static_cast<bool>(currentLayer);
    impl_->keyPatternButton_->setVisible(hasPropertyContext && hasLayerSelection);
  }
}

void ArtifactTimelineWidget::updateSelectionState()
{
  if (!impl_ || !impl_->currentLayerLabel_) {
    return;
  }

  ArtifactAbstractLayerPtr currentLayer;
  int selectedCount = 0;
  int selectedKeyframeCount = 0;
  QString compositionLabel = QStringLiteral("-");
  QString currentLayerName;
  qint64 frameLabelValue = qRound64(std::max(0.0, impl_->currentFrame_));
  if (auto *app = ArtifactApplicationManager::instance()) {
    if (auto *selection = app->layerSelectionManager()) {
      currentLayer = selection->currentLayer();
      selectedCount = static_cast<int>(selection->selectedLayers().size());
      if (impl_->layerTimelinePanel_ && currentLayer &&
          currentLayer->id() != impl_->lastAutoScrolledLayerId_) {
        impl_->layerTimelinePanel_->scrollToLayer(currentLayer->id());
        impl_->lastAutoScrolledLayerId_ = currentLayer->id();
      }
    }
  }
  if (auto *svc = ArtifactProjectService::instance()) {
    if (auto composition = svc->currentComposition().lock()) {
      const QString name = composition->settings().compositionName().toQString().trimmed();
      compositionLabel = name.isEmpty() ? composition->id().toString() : name;
    }
  }

  const int effectiveSelectedCount =
      selectedCount > 0 ? selectedCount : (currentLayer ? 1 : 0);

  if (currentLayer) {
    currentLayerName = currentLayer->layerName().trimmed();
    if (!impl_->lastCurrentLayerName_.isEmpty() &&
        impl_->lastCurrentLayerName_ != currentLayerName) {
      pushRecentLayerName(impl_->recentLayerNames_, impl_->lastCurrentLayerName_);
    }
    impl_->lastCurrentLayerName_ = currentLayerName;
    impl_->currentLayerLabel_->setText(QStringLiteral("Current: %1")
                                          .arg(currentLayerName.isEmpty() ? QStringLiteral("(unnamed)")
                                                                          : currentLayerName));
  } else {
    impl_->currentLayerLabel_->setText(QStringLiteral("Current: Open a composition"));
  }
  impl_->currentLayerLabel_->setVisible(false);
  if (impl_->recentLayerLabel_) {
    impl_->recentLayerLabel_->setText(formatRecentLayersText(impl_->recentLayerNames_));
    impl_->recentLayerLabel_->setVisible(false);
  }
  if (impl_->frameSummaryLabel_) {
    impl_->frameSummaryLabel_->setText(
        QStringLiteral("Status: %1 | Frame: %2").arg(compositionLabel).arg(frameLabelValue));
    impl_->frameSummaryLabel_->setVisible(false);
  }
  if (impl_->selectionSummaryLabel_) {
    QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>
        selectedMarkers;
    if (impl_->painterTrackView_) {
      selectedMarkers = impl_->painterTrackView_->selectedKeyframeMarkers();
      selectedKeyframeCount = static_cast<int>(selectedMarkers.size());
    }
    const bool selectedArea =
        impl_->painterTrackView_ &&
        selectedMarkersFormFlatArea(impl_->painterTrackView_->keyframeMarkersView(),
                                    selectedMarkers);
    const auto hoveredMarker =
        impl_->painterTrackView_ ? impl_->painterTrackView_->hoveredKeyframeMarker()
                                 : ArtifactTimelineTrackPainterView::KeyframeMarkerVisual{};
    if (effectiveSelectedCount <= 0 && selectedKeyframeCount <= 0) {
      impl_->selectionSummaryLabel_->setText(
          QStringLiteral("Selection: 0 layers | Select a layer to continue"));
    } else if (effectiveSelectedCount > 0 && selectedKeyframeCount <= 0) {
      impl_->selectionSummaryLabel_->setText(
          QStringLiteral("Selection: %1 layers | Keys: 0 | Lane: empty | Current: F%2 | Add/remove keyframe at playhead")
              .arg(effectiveSelectedCount)
              .arg(frameLabelValue));
    } else {
      QString selectionText =
          QStringLiteral("Selection: %1 layers | %2")
              .arg(effectiveSelectedCount)
              .arg(formatSelectedKeyframeSummary(selectedMarkers, frameLabelValue));
      if (selectedArea) {
        selectionText +=
            QStringLiteral(" | %1").arg(selectedAreaSummaryText(selectedMarkers));
      }
      if (!Artifact::Accessibility::reduceHoverDependency() &&
          hoveredMarker.trackIndex >= 0) {
        const QString hoveredText =
            formatHoveredKeyframeSummary(hoveredMarker, frameLabelValue);
        if (!hoveredText.isEmpty()) {
          const bool hoveredAtCurrent = std::llround(hoveredMarker.frame) == frameLabelValue;
          selectionText += hoveredAtCurrent
                               ? QStringLiteral(" | Hovered(current): %1").arg(hoveredText)
                               : QStringLiteral(" | Hovered: %1").arg(hoveredText);
        }
      }
      if (selectedKeyframeCount > 0) {
        qint64 nearestFrame = -1;
        qint64 nearestDelta = std::numeric_limits<qint64>::max();
        for (const auto& marker : selectedMarkers) {
          const qint64 markerFrame = static_cast<qint64>(std::llround(marker.frame));
          const qint64 delta = std::llabs(markerFrame - frameLabelValue);
          if (delta < nearestDelta) {
            nearestDelta = delta;
            nearestFrame = markerFrame;
          }
        }
        if (nearestFrame >= 0) {
          selectionText += nearestDelta == 0
                               ? QStringLiteral(" | Nearest: F%1 (current)").arg(nearestFrame)
                               : QStringLiteral(" | Nearest: F%1 (%2)")
                                     .arg(nearestFrame)
                                     .arg(QString::number(nearestFrame - frameLabelValue));
        }
      }
      impl_->selectionSummaryLabel_->setText(selectionText);
    }
    impl_->selectionSummaryLabel_->setVisible(false);
  }
  if (impl_->curveEditorSummaryLabel_) {
    const int curveCount = static_cast<int>(impl_->curveTracks_.size());
    impl_->curveEditorSummaryLabel_->setText(
        QStringLiteral("%1 | %2")
            .arg(compositionLabel)
            .arg(formatCurveTrackCountSummary(curveCount)));
  }
  if (impl_->curveEditor_ && impl_->graphEditorVisible_) {
    refreshCurveEditorTracks();
    if (impl_->curveEditor_) {
      impl_->curveEditor_->focusTrack(impl_->focusedCurveTrackIndex_);
    }
  } else {
    updateCurvePropertyList();
  }
}

void ArtifactTimelineWidget::syncPainterSelectionState(const bool forceRefresh)
{
  if (!impl_ || !impl_->painterTrackView_) {
    return;
  }

  ArtifactLayerSelectionManager *selection = nullptr;
  if (auto *app = ArtifactApplicationManager::instance()) {
    selection = app->layerSelectionManager();
  }
  const auto composition = safeCompositionLookup(impl_->compositionId_);
  impl_->painterTrackView_->syncSelectionState(
      composition, selection, impl_->trackRows_, forceRefresh);
  syncGpuTimelineSnapshot();
}

void ArtifactTimelineWidget::syncTimelineHorizontalOffset(const double offset)
{
  if (!impl_) {
    return;
  }
  const double clampedOffset =
      clampTimelineHorizontalOffset(impl_->painterTrackView_, offset);
  if (impl_->painterTrackView_) {
    impl_->painterTrackView_->setHorizontalOffset(clampedOffset);
  }
  if (impl_->scrubBar_) {
    impl_->scrubBar_->setRulerHorizontalOffset(clampedOffset);
  }
  if (impl_->workArea_) {
    impl_->workArea_->setRulerHorizontalOffset(clampedOffset);
  }
  syncPlayheadOverlay();
  syncGpuTimelineSnapshot();
}

void ArtifactTimelineWidget::syncTimelineVerticalOffset(const double offset)
{
  if (!impl_) {
    return;
  }
  // Re-entry guard: setting verticalOffset on one panel triggers its EventBus
  // publish (for ArtifactLayerPanelWidget) which would re-fire this subscription.
  // The guard ensures only the first call runs to completion.
  if (impl_->syncingVerticalOffset_) {
    return;
  }
  impl_->syncingVerticalOffset_ = true;
  if (impl_->painterTrackView_) {
    const QSignalBlocker blocker(impl_->painterTrackView_);
    if (std::abs(impl_->painterTrackView_->verticalOffset() - offset) > 0.0001) {
      impl_->painterTrackView_->setVerticalOffset(offset);
    }
  }
  if (impl_->layerTimelinePanel_) {
    const QSignalBlocker blocker(impl_->layerTimelinePanel_);
    if (std::abs(impl_->layerTimelinePanel_->verticalOffset() - offset) > 0.0001) {
      impl_->layerTimelinePanel_->setVerticalOffset(offset);
    }
  }
  impl_->syncingVerticalOffset_ = false;
  syncGpuTimelineSnapshot();
}

void ArtifactTimelineWidget::syncTimelineViewportFromNavigator()
{
  if (!impl_ || !impl_->painterTrackView_ || !impl_->workArea_ ||
      !impl_->navigator_) {
    return;
  }

  const double duration = impl_->painterTrackView_->durationFrames();
  const double navigatorStart = impl_->navigator_->startValue();
  const double range = std::max(
      0.01, static_cast<double>(impl_->navigator_->endValue() -
                                impl_->navigator_->startValue()));

  const int viewW = impl_->painterTrackView_->width();
  if (viewW <= 0) {
    return;
  }

  const double newZoom = viewW / (duration * range);
  impl_->syncingNavigatorViewport_ = true;
  impl_->painterTrackView_->setPixelsPerFrame(newZoom);
  if (impl_->scrubBar_) {
    impl_->scrubBar_->setRulerPixelsPerFrame(newZoom);
  }
  if (impl_->workArea_) {
    impl_->workArea_->setRulerPixelsPerFrame(newZoom);
  }

  zoomLevelChanged(newZoom * 100.0);

  const double offset = navigatorStart * duration * newZoom;
  syncTimelineHorizontalOffset(offset);
  impl_->syncingNavigatorViewport_ = false;
  syncPlayheadOverlay();
}

void ArtifactTimelineWidget::syncTimelineViewportAfterResize()
{
  if (!impl_ || !impl_->painterTrackView_ || !impl_->workArea_ ||
      !impl_->navigator_) {
    return;
  }

  // Width changes must never rescale content. pixelsPerFrame is an explicit
  // user/navigator decision; re-deriving it from the widget width makes every
  // clip jump whenever the surrounding layout settles by a pixel or two.
  // Only the scroll clamp and the navigator range follow the new width.
  auto *view = impl_->painterTrackView_;
  if (view->width() <= 0) {
    return;
  }

  // Re-clamp against the new width, then republish the unchanged zoom. The
  // TimelineZoomLevelChangedEvent subscription already re-derives the
  // navigator range from the current offset/pixelsPerFrame, so the navigator
  // tracks the visible window without a fit-to-width pass.
  const double ppf = std::max(0.001, view->pixelsPerFrame());
  syncTimelineHorizontalOffset(view->horizontalOffset());
  zoomLevelChanged(ppf * 100.0);
  syncPlayheadOverlay();
}

void ArtifactTimelineWidget::syncGpuTimelineSnapshot()
{
  if (!impl_ || !impl_->gpuTimelineWindow_ ||
      !impl_->painterTrackView_ || !impl_->gpuTimelinePreviewEnabled_) {
    return;
  }

  // Throttle continuous snapshot requests (e.g. during mouse scrubbing/dragging)
  // to avoid flooding the GUI thread with snapshot rebuilds (~60 FPS / 16ms cadence).
  constexpr auto kMinSnapshotInterval = std::chrono::milliseconds(16);
  const auto now = std::chrono::steady_clock::now();
  const auto elapsed = now - impl_->lastGpuTimelineSnapshot_;

  if (elapsed < kMinSnapshotInterval) {
    if (!impl_->gpuTimelineSnapshotTimer_) {
      impl_->gpuTimelineSnapshotTimer_ = new QTimer(this);
      impl_->gpuTimelineSnapshotTimer_->setSingleShot(true);
      QObject::connect(impl_->gpuTimelineSnapshotTimer_, &QTimer::timeout, this,
                       [this]() {
                         if (impl_ && impl_->gpuTimelinePreviewEnabled_) {
                           syncGpuTimelineSnapshot();
                         }
                       });
    }
    if (!impl_->gpuTimelineSnapshotTimer_->isActive()) {
      const auto remainingMs = static_cast<int>(
          std::chrono::duration_cast<std::chrono::milliseconds>(
              kMinSnapshotInterval - elapsed).count());
      impl_->gpuTimelineSnapshotTimer_->start(std::max(1, remainingMs));
    }
    return;
  }

  if (impl_->gpuTimelineSnapshotPending_) {
    return;
  }
  impl_->gpuTimelineSnapshotPending_ = true;
  if (impl_->gpuTimelineSnapshotTimer_ && impl_->gpuTimelineSnapshotTimer_->isActive()) {
    impl_->gpuTimelineSnapshotTimer_->stop();
  }
  QMetaObject::invokeMethod(
      this,
      [this]() {
        if (!impl_) {
          return;
        }
        impl_->gpuTimelineSnapshotPending_ = false;
        impl_->lastGpuTimelineSnapshot_ = std::chrono::steady_clock::now();
        buildGpuTimelineSnapshot();
      },
      Qt::QueuedConnection);
}

void ArtifactTimelineWidget::syncGpuCurveSnapshot()
{
  if (!impl_ || !impl_->gpuCurveWindow_ || !impl_->curveEditor_ ||
      !impl_->graphEditorVisible_ || impl_->gpuCurveSnapshotPending_) {
    return;
  }
  impl_->gpuCurveSnapshotPending_ = true;
  QMetaObject::invokeMethod(
      this,
      [this]() {
        if (!impl_) return;
        impl_->gpuCurveSnapshotPending_ = false;
        buildGpuCurveSnapshot();
      },
      Qt::QueuedConnection);
}

void ArtifactTimelineWidget::buildGpuCurveSnapshot()
{
  if (!impl_ || !impl_->gpuCurveWindow_ || !impl_->curveEditor_ ||
      !impl_->graphEditorVisible_) {
    return;
  }

  const auto* editor = impl_->curveEditor_;
  const QRectF plot = editor->visualPlotRect();
  const QRectF view = editor->visualViewRange();
  if (plot.width() <= 1.0 || plot.height() <= 1.0 ||
      view.width() <= 0.0001 || view.height() <= 0.0001) {
    return;
  }

  DiligentTimelineVisualSnapshot snapshot;
  snapshot.generation = ++impl_->gpuCurveSnapshotGeneration_;
  snapshot.background = QColor(21, 25, 29);
  snapshot.rects.push_back({plot, QColor(24, 29, 33)});

  const auto& tracks = editor->tracks();
  std::size_t keyCount = 0;
  for (const auto& track : tracks) keyCount += track.keys.size();
  snapshot.lines.reserve(static_cast<int>(keyCount * 30 + 48));
  snapshot.triangles.reserve(static_cast<int>(keyCount * 56 + 4));
  snapshot.texts.reserve(static_cast<int>(tracks.size() + 24));

  const auto niceStep = [](const double range, const int targetLines) {
    const double rough = std::max(1.0e-6, range / targetLines);
    const double magnitude = std::pow(10.0, std::floor(std::log10(rough)));
    const double normalized = rough / magnitude;
    return (normalized < 1.5 ? 1.0 : normalized < 3.5 ? 2.0
                             : normalized < 7.5 ? 5.0 : 10.0) * magnitude;
  };
  const double xMin = view.left();
  const double xMax = view.left() + view.width();
  const double yMin = view.top();
  const double yMax = view.top() + view.height();
  const double xStep = niceStep(view.width(), 10);
  const double yStep = niceStep(view.height(), 8);
  const auto clampToPlot = [&plot](const QPointF& point) {
    return QPointF(std::clamp(point.x(), plot.left(), plot.right()),
                   std::clamp(point.y(), plot.top(), plot.bottom()));
  };
  const QColor grid(76, 87, 96, 92);
  const QColor gridText(143, 155, 165, 190);
  for (double frame = std::ceil(xMin / xStep) * xStep;
       frame <= xMax + xStep * 0.25; frame += xStep) {
    const QPointF point = editor->visualPoint(-1, static_cast<float>(frame), 0.0f);
    snapshot.lines.push_back({QPointF(point.x(), plot.top()),
                              QPointF(point.x(), plot.bottom()), grid, 1.0f});
    snapshot.texts.push_back(
        {QPointF(point.x() + 3.0, plot.top() - 8.0),
         ArtifactCore::UniString(QString::number(frame, 'f', 0)), gridText, 10.0f});
  }
  for (double value = std::ceil(yMin / yStep) * yStep;
       value <= yMax + yStep * 0.25; value += yStep) {
    const QPointF point = editor->visualPoint(-1, 0.0f, static_cast<float>(value));
    const QColor lineColor = std::abs(value) < yStep * 0.05
                                 ? QColor(105, 119, 139, 150) : grid;
    snapshot.lines.push_back({QPointF(plot.left(), point.y()),
                              QPointF(plot.right(), point.y()), lineColor, 1.0f});
    snapshot.texts.push_back(
        {QPointF(5.0, point.y() + 4.0),
         ArtifactCore::UniString(QStringLiteral("%1 px").arg(value, 0, 'f', 0)),
         gridText, 10.0f});
  }

  const auto cubic = [](const double t, const double p0, const double p1,
                        const double p2, const double p3) {
    const double u = 1.0 - t;
    return u * u * u * p0 + 3.0 * u * u * t * p1 +
           3.0 * u * t * t * p2 + t * t * t * p3;
  };
  const int selectedTrack = editor->visualSelectedTrack();
  for (int trackIndex = 0; trackIndex < static_cast<int>(tracks.size());
       ++trackIndex) {
    const auto& track = tracks[trackIndex];
    if (!track.visible || track.keys.empty()) continue;
    QColor curveColor = track.color;
    const bool focused = trackIndex == selectedTrack;
    if (focused) curveColor = curveColor.lighter(125);
    QColor areaColor = curveColor;
    areaColor.setAlpha(focused ? 34 : 16);
    const float thickness = focused ? 2.5f : 1.75f;

    QPointF previous = clampToPlot(editor->visualPoint(
        trackIndex, static_cast<float>(track.keys.front().frame),
        track.keys.front().value));
    for (int keyIndex = 0;
         keyIndex + 1 < static_cast<int>(track.keys.size()); ++keyIndex) {
      const auto& left = track.keys[keyIndex];
      const auto& right = track.keys[keyIndex + 1];
      const QPointF rightPoint = editor->visualPoint(
          trackIndex, static_cast<float>(right.frame), right.value);
      const int curveSamples = left.constant
          ? 2
          : std::clamp(static_cast<int>(
                           std::abs(rightPoint.x() - previous.x()) / 18.0),
                       4, 24);
      for (int sample = 1; sample <= curveSamples; ++sample) {
        const double t = static_cast<double>(sample) / curveSamples;
        double frame = 0.0;
        double value = 0.0;
        if (left.constant) {
          frame = left.frame + (right.frame - left.frame) * t;
          value = sample == curveSamples ? right.value : left.value;
        } else {
          frame = cubic(t, static_cast<double>(left.frame),
                        static_cast<double>(left.frame + left.outHandleFrame),
                        static_cast<double>(right.frame + right.inHandleFrame),
                        static_cast<double>(right.frame));
          value = cubic(t, left.value,
                        left.value + left.outHandleValue,
                        right.value + right.inHandleValue, right.value);
        }
        const QPointF current = clampToPlot(editor->visualPoint(
            trackIndex, static_cast<float>(frame), static_cast<float>(value)));
        snapshot.lines.push_back({previous, current, curveColor, thickness});
        snapshot.triangles.push_back(
            {previous, current, QPointF(current.x(), plot.bottom()), areaColor});
        snapshot.triangles.push_back(
            {previous, QPointF(current.x(), plot.bottom()),
             QPointF(previous.x(), plot.bottom()), areaColor});
        previous = current;
      }
    }

    int keyIndex = 0;
    for (const auto& key : track.keys) {
      const QPointF keyPoint = editor->visualPoint(
          trackIndex, static_cast<float>(key.frame), key.value);
      if (!plot.contains(keyPoint)) {
        ++keyIndex;
        continue;
      }
      const bool selected = editor->visualKeySelected(trackIndex, keyIndex);
      const QColor keyColor = selected ? QColor(236, 177, 71) : curveColor;
      const double radius = selected ? 5.5 : 4.0;
      if (selected) {
        constexpr double kSelectionRadius = 7.5;
        const QColor selectionOutline(242, 244, 240);
        snapshot.triangles.push_back(
            {QPointF(keyPoint.x(), keyPoint.y() - kSelectionRadius),
             QPointF(keyPoint.x() + kSelectionRadius, keyPoint.y()),
             QPointF(keyPoint.x(), keyPoint.y() + kSelectionRadius),
             selectionOutline});
        snapshot.triangles.push_back(
            {QPointF(keyPoint.x(), keyPoint.y() - kSelectionRadius),
             QPointF(keyPoint.x(), keyPoint.y() + kSelectionRadius),
             QPointF(keyPoint.x() - kSelectionRadius, keyPoint.y()),
             selectionOutline});
      }
      snapshot.triangles.push_back(
          {QPointF(keyPoint.x(), keyPoint.y() - radius),
           QPointF(keyPoint.x() + radius, keyPoint.y()),
           QPointF(keyPoint.x(), keyPoint.y() + radius), keyColor});
      snapshot.triangles.push_back(
          {QPointF(keyPoint.x(), keyPoint.y() - radius),
           QPointF(keyPoint.x(), keyPoint.y() + radius),
           QPointF(keyPoint.x() - radius, keyPoint.y()), keyColor});
      // CE-14 / parity with the widget: a derived graph has computed handles
      // and zero-length handles sit on the key, so neither is drawn.
      if (selected && !editor->derivedGraphMode()) {
        const QColor handleColor(245, 245, 240, 220);
        const bool hasInHandle =
            key.inHandleFrame != 0 || std::abs(key.inHandleValue) > 1e-6f;
        const bool hasOutHandle =
            key.outHandleFrame != 0 || std::abs(key.outHandleValue) > 1e-6f;
        if (keyIndex > 0 && hasInHandle) {
          const QPointF handle = clampToPlot(editor->visualPoint(
              trackIndex, static_cast<float>(key.frame + key.inHandleFrame),
              key.value + key.inHandleValue));
          snapshot.lines.push_back({keyPoint, handle, handleColor, 1.5f});
          snapshot.rects.push_back(
              {QRectF(handle.x() - 3.0, handle.y() - 3.0, 6.0, 6.0),
               QColor(236, 177, 71)});
        }
        if (keyIndex + 1 < static_cast<int>(track.keys.size()) && hasOutHandle) {
          const QPointF handle = clampToPlot(editor->visualPoint(
              trackIndex, static_cast<float>(key.frame + key.outHandleFrame),
              key.value + key.outHandleValue));
          snapshot.lines.push_back({keyPoint, handle, handleColor, 1.5f});
          snapshot.rects.push_back(
              {QRectF(handle.x() - 3.0, handle.y() - 3.0, 6.0, 6.0),
               QColor(236, 177, 71)});
        }
      }
      ++keyIndex;
    }
    const double legendY = plot.top() + 18.0 + trackIndex * 18.0;
    const double legendX = std::max(plot.left() + 8.0, plot.right() - 132.0);
    snapshot.rects.push_back(
        {QRectF(legendX, legendY - 8.0, 20.0, 3.0), curveColor});
    snapshot.texts.push_back(
        {QPointF(legendX + 28.0, legendY),
         ArtifactCore::UniString(track.name), curveColor, 10.5f});
  }

  const QPointF playhead = editor->visualPoint(
      -1, static_cast<float>(editor->currentFrame()), 0.0f);
  if (playhead.x() >= plot.left() && playhead.x() <= plot.right()) {
    const QColor playheadColor = TimelinePlayheadDraw::playheadColor();
    const QColor playheadCapColor(174, 184, 196);
    snapshot.lines.push_back({QPointF(playhead.x(), plot.top()),
                              QPointF(playhead.x(), plot.bottom()),
                              playheadColor, 2.0f});
    snapshot.triangles.push_back({QPointF(playhead.x() - 5.0, plot.top()),
                                  QPointF(playhead.x() + 5.0, plot.top()),
                                  QPointF(playhead.x(), plot.top() + 8.0),
                                  playheadCapColor});
    snapshot.triangles.push_back({QPointF(playhead.x() - 1.35, plot.top() + 1.0),
                                  QPointF(playhead.x() + 1.35, plot.top() + 1.0),
                                  QPointF(playhead.x(), plot.top() + 7.5),
                                  playheadColor});
  }
  impl_->gpuCurveWindow_->setSnapshot(std::move(snapshot));
}

void ArtifactTimelineWidget::buildGpuTimelineSnapshot()
{
  if (!impl_ || !impl_->gpuTimelineWindow_ ||
      !impl_->painterTrackView_ || !impl_->gpuTimelinePreviewEnabled_) {
    return;
  }

  // Keep the timeline's editing field distinct from the surrounding charcoal
  // chrome.  The reference uses a cool, mid-slate grid field so timing marks
  // remain readable even when a composition has only one short layer span.

  const auto *view = impl_->painterTrackView_;
  const double ppf = std::max(0.001, view->pixelsPerFrame());
  const double horizontalOffset = view->horizontalOffset();
  const double verticalOffset = view->verticalOffset();
  // The snapshot is rasterized by the QWindow, so its logical size is the only
  // authoritative viewport. The container widget can still be one layout cycle
  // ahead of the native surface; using it here clipped the right edge of every
  // clip until the next snapshot landed.
  const int surfaceWidth =
      impl_->gpuTimelineWindow_ ? impl_->gpuTimelineWindow_->width() : 0;
  const int surfaceHeight =
      impl_->gpuTimelineWindow_ ? impl_->gpuTimelineWindow_->height() : 0;
  const int viewportWidth = surfaceWidth > 0
      ? surfaceWidth
      : std::max(1, impl_->gpuTimelineContainer_
                        ? impl_->gpuTimelineContainer_->width()
                        : view->width());
  const int viewportHeight = surfaceHeight > 0
      ? surfaceHeight
      : std::max(1, impl_->gpuTimelineContainer_
                        ? impl_->gpuTimelineContainer_->height()
                        : view->height());
  const auto& clips = view->clipsView();
  const auto& keyframeMarkers = view->keyframeMarkersView();
  const auto& compositionMarkers = view->compositionMarkersView();
  const auto hoveredClip = view->hoveredClip();
  const quint64 visualRevision = view->timelineVisualRevision();
  ArtifactTimelineTrackPainterView::TrackClipVisual dragClip;
  const bool hasDragClip = view->activeDragClip(dragClip);
  const QString dragClipId = hasDragClip ? dragClip.clipId : QString{};
  const bool keyframePreview = view->isKeyframeEditing();

  const QColor playheadColor = TimelinePlayheadDraw::playheadColor();
  const QColor playheadCapColor(174, 184, 196);

  // Static ABC (rows, grid, clips, markers) is reused while geometry and
  // visual data are unchanged, so playback ticks and playhead seeking only pay
  // for the dynamic tail below.
  auto& staticCache = impl_->gpuTimelineStatic_;
  const bool staticHit =
      staticCache.valid &&
      staticCache.ppf == ppf && staticCache.hOff == horizontalOffset &&
      staticCache.vOff == verticalOffset && staticCache.vpW == viewportWidth &&
      staticCache.vpH == viewportHeight &&
      staticCache.revision == visualRevision &&
      staticCache.excludedDragClipId == dragClipId &&
      staticCache.keyframePreview == keyframePreview;
  const auto& trackTops = view->trackTopsView();
  if (trackTops.size() != view->trackCount()) {
    // Track rows and their top cache are briefly out of sync while a layer is
    // added or removed. Drop the cached lane instead of returning with a stale
    // one live, otherwise the old geometry stays on screen until something
    // else happens to invalidate it.
    impl_->gpuTimelineStatic_.valid = false;
    impl_->gpuTimelineDynamicValid_ = false;
    return;
  }
  const auto trackTop = [&](const int track) {
    return static_cast<double>(trackTops[track]) - verticalOffset;
  };
  if (!staticHit) {
  DiligentTimelineVisualSnapshot snapshot;
  snapshot.generation = ++impl_->gpuTimelineStaticSnapshotGeneration_;
  snapshot.background = QColor(35, 39, 43);
  // Reserve once for the visible timeline primitives. Snapshot construction is
  // coalesced, but it can still run during a scroll or playback update.
  snapshot.rects.reserve(view->trackCount() + clips.size() * 7);
  snapshot.lines.reserve(view->trackCount() * 2 + clips.size() * 4 +
                         keyframeMarkers.size() * 4 + compositionMarkers.size() + 32);
  snapshot.triangles.reserve(keyframeMarkers.size() * 2 + compositionMarkers.size() * 2 + 2);
  snapshot.texts.reserve(clips.size() + compositionMarkers.size());
  snapshot.waveforms.reserve(clips.size());
  snapshot.images.reserve(clips.size() * 5);

  // Match the charcoal layer table across the split.
  const QColor rowBase(35, 39, 43);
  const QColor rowAlternate(38, 42, 46);
  const QColor selectedRow(35, 62, 85);
  const QColor separator(70, 80, 87, 72);
  const QColor selectedClip(39, 104, 169);
  const QColor selectionEdge(171, 211, 238);
  const QColor selectedKey(228, 173, 83);

  // Build the selected-row mask once.  The previous per-row scan made static
  // snapshot construction O(trackCount * clipCount), which becomes visible
  // while scrubbing or editing projects with many clips.
  QVector<quint8> selectedRows(view->trackCount(), 0);
  QSet<LayerID> highlightedTransitionSources;
  for (const auto& clip : clips) {
    if (clip.selected && clip.trackIndex >= 0 &&
        clip.trackIndex < selectedRows.size()) {
      selectedRows[clip.trackIndex] = 1;
    }
    if (clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Transition &&
        (clip.selected || clip.clipId == hoveredClip.clipId)) {
      for (const LayerID& sourceId : clip.transitionSourceLayerIds) {
        highlightedTransitionSources.insert(sourceId);
      }
    }
  }

  for (int track = 0; track < view->trackCount(); ++track) {
    const double top = trackTop(track);
    const double height = std::max(1, view->trackHeight(track));
    if (top + height < 0.0 || top > viewportHeight) {
      continue;
    }
    const bool rowSelected = selectedRows[track] != 0;
    const QColor rowColor = rowSelected
                                ? selectedRow
                                : ((track & 1) != 0 ? rowAlternate : rowBase);
    snapshot.rects.push_back({QRectF(0.0, top, viewportWidth, height),
                              rowColor});
    snapshot.lines.push_back({QPointF(0.0, top + height - 0.5),
                              QPointF(viewportWidth, top + height - 0.5),
                              separator, 1.0f});
  }

  const double firstFrame = horizontalOffset / ppf;
  const double lastFrame = (horizontalOffset + viewportWidth) / ppf;
  // Match the painter surface: sparse major lines and only readable medium
  // divisions. Fine subdivisions belong on the ruler, not across every row.
  int majorStep = 1;
  while (static_cast<double>(majorStep) * ppf < 120.0) {
    if (majorStep == 1) {
      majorStep = 2;
    } else if (majorStep == 2) {
      majorStep = 5;
    } else {
      majorStep *= 2;
    }
  }
  const int mediumStep = std::max(1, majorStep / 2);
  const QColor majorGridColor(91, 103, 111, 44);
  const QColor mediumGridColor(80, 91, 99, 18);
  const int firstGridFrame =
      std::max(0, static_cast<int>(std::floor(firstFrame)));
  const int lastGridFrame = static_cast<int>(std::ceil(lastFrame));
  for (int frame = firstGridFrame; frame <= lastGridFrame; ++frame) {
    const bool major = (frame % majorStep) == 0;
    const bool medium = !major && (frame % mediumStep) == 0 &&
                        mediumStep * ppf >= 32.0;
    if (!major && !medium) {
      continue;
    }
    const double x = static_cast<double>(frame) * ppf - horizontalOffset;
    const QColor& color = major ? majorGridColor : mediumGridColor;
    snapshot.lines.push_back({QPointF(x, 0.0), QPointF(x, viewportHeight),
                              color, 1.0f});
  }

  for (const auto& clip : clips) {
    if (hasDragClip && clip.clipId == dragClipId) {
      continue;
    }
    if (clip.trackIndex < 0 || clip.trackIndex >= view->trackCount()) {
      continue;
    }
    const double x = clip.startFrame * ppf - horizontalOffset;
    const double width = std::max(1.0, clip.durationFrame * ppf);
    if (clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Transition) {
      const bool isHovered = clip.clipId == hoveredClip.clipId;
      const bool showRange = clip.selected;
      const double markerWidth = 18.0;
      const double visualX = showRange ? x : x + width * 0.5 - markerWidth * 0.5;
      const double visualWidth = showRange ? width : markerWidth;
      const double trackHeight =
          static_cast<double>(view->trackHeight(clip.trackIndex));
      const double height = std::min(16.0, std::max(10.0, trackHeight - 8.0));
      const double top = trackTop(clip.trackIndex) +
          (trackHeight - height) * 0.5;
      if (visualX + visualWidth < 0.0 || visualX > viewportWidth ||
          top + height < 0.0 || top > viewportHeight) {
        continue;
      }
      const QColor transitionFill = clip.selected
          ? QColor(245, 174, 32)
          : (isHovered ? QColor(255, 193, 67) : clip.fillColor);
      snapshot.rects.push_back(
          {QRectF(visualX, top, visualWidth, height), transitionFill});
      QColor transitionEdge = clip.selected ? selectionEdge
                                             : transitionFill.lighter(135);
      transitionEdge.setAlpha(clip.selected || isHovered ? 235 : 185);
      snapshot.lines.push_back({QPointF(visualX, top),
                                QPointF(visualX + visualWidth, top),
                                transitionEdge, clip.selected ? 1.8f : 1.0f});
      snapshot.lines.push_back({QPointF(visualX, top + height),
                                QPointF(visualX + visualWidth, top + height),
                                transitionEdge, clip.selected ? 1.8f : 1.0f});
      if (clip.selected) {
        snapshot.lines.push_back({QPointF(visualX + 1.0, top + 1.0),
                                  QPointF(visualX + 1.0, top + height - 1.0),
                                  selectionEdge, 1.6f});
        snapshot.lines.push_back({QPointF(visualX + visualWidth - 1.0, top + 1.0),
                                  QPointF(visualX + visualWidth - 1.0, top + height - 1.0),
                                  selectionEdge, 1.6f});
      }
      if (!clip.selected) {
        snapshot.texts.push_back(
            {QPointF(visualX + 6.0, top + height * 0.72),
             ArtifactCore::UniString(QStringLiteral("T")),
             QColor(28, 31, 36), 9.5f});
      } else if (visualWidth >= 34.0) {
        snapshot.texts.push_back(
            {QPointF(visualX + 7.0, top + height * 0.70),
             ArtifactCore::UniString(clip.title), QColor(35, 39, 43), 9.5f});
      }
      continue;
    }
    const bool isRelationship =
        clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::GroupContainer;
    const double trackHeight =
        static_cast<double>(view->trackHeight(clip.trackIndex));
    const double height = isRelationship
        ? std::min(16.0, std::max(10.0, trackHeight - 8.0))
        // The approved mock uses substantial layer bars with a narrow gutter.
        : std::max(14.0, trackHeight - 6.0);
    const double top = trackTop(clip.trackIndex) +
        (static_cast<double>(view->trackHeight(clip.trackIndex)) - height) * 0.5;
    if (x + width < 0.0 || x > viewportWidth ||
        top + height < 0.0 || top > viewportHeight) {
      continue;
    }
    const QColor fill = clip.selected ? selectedClip : clip.fillColor;
    snapshot.rects.push_back({QRectF(x, top, width, height), fill});
    if (clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Video &&
        !clip.videoThumbnails.isEmpty() && width > 36.0 && height > 18.0) {
      const double tileWidth = width /
          static_cast<double>(clip.videoThumbnails.size());
      for (int thumbnailIndex = 0;
           thumbnailIndex < clip.videoThumbnails.size(); ++thumbnailIndex) {
        const QImage& thumbnail = clip.videoThumbnails[thumbnailIndex];
        if (thumbnail.isNull()) {
          continue;
        }
        const QRectF tileRect(
            x + tileWidth * thumbnailIndex, top, tileWidth + 0.5, height);
        const QSizeF fittedSize = QSizeF(thumbnail.size()).scaled(
            tileRect.size(), Qt::KeepAspectRatio);
        const QRectF imageRect(tileRect.center().x() - fittedSize.width() * 0.5,
                               tileRect.center().y() - fittedSize.height() * 0.5,
                               fittedSize.width(), fittedSize.height());
        snapshot.images.push_back({imageRect, thumbnail});
      }
    }
    if (clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Generic &&
        !clip.imageThumbnail.isNull() && width > 36.0 && height > 18.0) {
      const QSizeF fittedSize = QSizeF(clip.imageThumbnail.size()).scaled(
          QSizeF(width, height), Qt::KeepAspectRatio);
      const QRectF imageRect(x + (width - fittedSize.width()) * 0.5,
                             top + (height - fittedSize.height()) * 0.5,
                             fittedSize.width(), fittedSize.height());
      snapshot.images.push_back({imageRect, clip.imageThumbnail});
    }
    if (clip.selected && !clip.shapePathVertices.isEmpty() &&
        width >= 54.0 && height >= 20.0) {
      const int vertexCount = std::min(
          static_cast<int>(clip.shapePathVertices.size()), 48);
      QPointF anchors[48];
      const auto mapPathPoint = [&](const QPointF& point) {
        return QPointF(x + point.x() * width, top + point.y() * height);
      };
      const QColor pathColor(242, 247, 252, 220);
      const QColor inHandleColor(112, 196, 235, 190);
      const QColor outHandleColor(242, 190, 102, 190);
      for (int index = 0; index < vertexCount; ++index) {
        const auto& vertex = clip.shapePathVertices[index];
        anchors[index] = mapPathPoint(vertex.anchor);
        const QPointF inHandle = mapPathPoint(vertex.inHandle);
        const QPointF outHandle = mapPathPoint(vertex.outHandle);
        if (QLineF(anchors[index], inHandle).length() > 1.0) {
          snapshot.lines.push_back({anchors[index], inHandle,
                                    inHandleColor, 0.8f});
          snapshot.rects.push_back(
              {QRectF(inHandle.x() - 1.4, inHandle.y() - 1.4, 2.8, 2.8),
               inHandleColor});
        }
        if (QLineF(anchors[index], outHandle).length() > 1.0) {
          snapshot.lines.push_back({anchors[index], outHandle,
                                    outHandleColor, 0.8f});
          snapshot.rects.push_back(
              {QRectF(outHandle.x() - 1.4, outHandle.y() - 1.4, 2.8, 2.8),
               outHandleColor});
        }
        snapshot.rects.push_back(
            {QRectF(anchors[index].x() - 2.0, anchors[index].y() - 2.0,
                    4.0, 4.0), pathColor});
      }
      for (int index = 1; index < vertexCount; ++index) {
        snapshot.lines.push_back({anchors[index - 1], anchors[index],
                                  pathColor, 1.25f});
      }
      if (clip.shapePathClosed && vertexCount > 2) {
        snapshot.lines.push_back({anchors[vertexCount - 1], anchors[0],
                                  pathColor, 1.25f});
      }
    }
    if (!clip.title.isEmpty() && width >= 30.0 && height >= 14.0) {
      QColor labelColor(242, 246, 250, clip.selected ? 242 : 205);
      snapshot.texts.push_back(
          {QPointF(x + 9.0, top + height * 0.69),
           ArtifactCore::UniString(clip.title), labelColor,
           clip.textFontFamily.isEmpty()
               ? 10.5f
               : static_cast<float>(std::clamp(
                     qRound(clip.textFontSize * 0.22f), 9, 15)),
           clip.textFontFamily});
    }
    if (clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Video &&
        clip.sourceState != ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Ready &&
        width >= 28.0) {
      const bool proxy = clip.sourceState ==
          ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Proxy;
      const QRectF badge(x + width - 14.0, top + 3.0, 11.0, 11.0);
      snapshot.rects.push_back(
          {badge, proxy ? QColor(240, 181, 63) : QColor(222, 86, 76)});
      snapshot.texts.push_back(
          {QPointF(badge.x() + 3.0, badge.y() + 8.8),
           ArtifactCore::UniString(proxy ? QStringLiteral("P")
                                         : QStringLiteral("!")),
           QColor(35, 39, 43), 8.0f});
    }
    if (clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Video &&
        clip.videoHasAudio && width >= 48.0) {
      const double badgeRightInset = (clip.audioMuted ? 28.0 : 14.0) +
          (clip.sourceState == ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Ready
               ? 0.0 : 14.0);
      const QRectF badge(x + width - badgeRightInset, top + 3.0, 11.0, 11.0);
      snapshot.rects.push_back({badge, QColor(35, 39, 43, 205)});
      snapshot.texts.push_back(
          {QPointF(badge.x() + 3.0, badge.y() + 8.8),
           ArtifactCore::UniString(QStringLiteral("A")),
           QColor(242, 246, 250, 225), 8.0f});
    }
    if (clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Video &&
        clip.audioMuted && width >= 48.0) {
      const double badgeRightInset = (clip.videoHasAudio ? 28.0 : 14.0) +
          (clip.sourceState == ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Ready
               ? 0.0 : 14.0);
      const QRectF badge(x + width - badgeRightInset, top + 3.0, 11.0, 11.0);
      snapshot.rects.push_back({badge, QColor(35, 39, 43, 205)});
      snapshot.texts.push_back(
          {QPointF(badge.x() + 3.0, badge.y() + 8.8),
           ArtifactCore::UniString(QStringLiteral("M")),
           QColor(242, 246, 250, 225), 8.0f});
    }
    if (clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Video &&
        clip.videoSourceIdentity != ArtifactTimelineTrackPainterView::TrackClipVisual::VideoSourceIdentity::Unlinked &&
        width >= 62.0) {
      const double rightInset = 14.0 +
          (clip.sourceState == ArtifactTimelineTrackPainterView::TrackClipVisual::SourceState::Ready ? 0.0 : 14.0) +
          (clip.audioMuted ? 14.0 : 0.0) +
          (clip.videoHasAudio ? 14.0 : 0.0);
      const QRectF badge(x + width - rightInset, top + 3.0, 11.0, 11.0);
      snapshot.rects.push_back({badge, QColor(35, 39, 43, 205)});
      snapshot.texts.push_back(
          {QPointF(badge.x() + 3.0, badge.y() + 8.8),
           ArtifactCore::UniString(
               clip.videoSourceIdentity == ArtifactTimelineTrackPainterView::TrackClipVisual::VideoSourceIdentity::Localized
                   ? QStringLiteral("L") : QStringLiteral("S")),
           QColor(242, 246, 250, 225), 8.0f});
    }
    QColor edge = clip.selected ? selectionEdge : fill.lighter(132);
    edge.setAlpha(clip.selected ? 235 : 180);
    // The top and bottom highlights make the layer span legible without
    // adding labels before the GPU text path exists.
    QColor highlight = edge;
    highlight.setAlpha(clip.selected ? 245 : 178);
    snapshot.lines.push_back({QPointF(x, top + 0.5),
                              QPointF(x + width, top + 0.5), highlight,
                              1.0f});
    snapshot.lines.push_back({QPointF(x, top + height - 0.5),
                              QPointF(x + width, top + height - 0.5),
                              highlight, 1.0f});
    snapshot.lines.push_back({QPointF(x, top), QPointF(x, top + height),
                              edge, clip.selected ? 1.5f : 1.0f});
    snapshot.lines.push_back({QPointF(x + width, top),
                              QPointF(x + width, top + height), edge,
                              clip.selected ? 1.5f : 1.0f});
    // Muted end caps make the in/out boundary visible at a glance without
    // relying on an always-on selection outline.  The brighter caps remain
    // reserved for an actively selected clip.
    QColor trimCap = clip.selected ? selectionEdge : fill.darker(132);
    trimCap.setAlpha(clip.selected ? 235 : 150);
    const double capWidth = std::min(4.0, std::max(1.0, width * 0.12));
    snapshot.rects.push_back({QRectF(x, top + 1.0, capWidth,
                                     std::max(1.0, height - 2.0)), trimCap});
    snapshot.rects.push_back({QRectF(x + width - capWidth, top + 1.0,
                                     capWidth, std::max(1.0, height - 2.0)),
                              trimCap});
    if (clip.selected) {
      snapshot.rects.push_back({QRectF(x, top, 3.0, height), selectionEdge});
      snapshot.rects.push_back(
          {QRectF(x + std::max(0.0, width - 3.0), top, 3.0, height),
           selectionEdge});
    }
    if (clip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Audio &&
        !clip.waveformPeaks.isEmpty()) {
      QColor waveformColor(235, 242, 248, clip.audioMuted ? 42 : 116);
      snapshot.waveforms.push_back(
          {QRectF(x, top, width, height), clip.waveformPeaks, waveformColor});
    }
  }

  for (const auto& marker : keyframeMarkers) {
    if (keyframePreview && marker.selected) {
      continue;
    }
    if (marker.trackIndex < 0 || marker.trackIndex >= view->trackCount()) {
      continue;
    }
    const double x = marker.frame * ppf - horizontalOffset;
    const double y = trackTop(marker.trackIndex) +
                     view->trackHeight(marker.trackIndex) * 0.5;
    constexpr double radius = 4.0;
    if (x < -radius || x > viewportWidth + radius ||
        y < -radius || y > viewportHeight + radius) {
      continue;
    }
    // Selection-only here; the passing-playhead emphasis is overlaid by the
    // dynamic tail so this section stays frame-independent (cacheable).
    QColor color = marker.selected ? selectedKey : marker.color;
    snapshot.triangles.push_back({QPointF(x, y - radius),
                                  QPointF(x + radius, y),
                                  QPointF(x, y + radius), color});
    snapshot.triangles.push_back({QPointF(x, y - radius),
                                  QPointF(x, y + radius),
                                  QPointF(x - radius, y), color});
    if (marker.selected) {
      QColor outline(245, 245, 245, 230);
      snapshot.lines.push_back({QPointF(x, y - radius),
                                QPointF(x + radius, y), outline, 1.0f});
      snapshot.lines.push_back({QPointF(x + radius, y),
                                QPointF(x, y + radius), outline, 1.0f});
      snapshot.lines.push_back({QPointF(x, y + radius),
                                QPointF(x - radius, y), outline, 1.0f});
      snapshot.lines.push_back({QPointF(x - radius, y),
                                QPointF(x, y - radius), outline, 1.0f});
    }
  }

  for (const auto& sourceClip : clips) {
    if (sourceClip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Transition ||
        !highlightedTransitionSources.contains(sourceClip.layerId) ||
        sourceClip.trackIndex < 0 || sourceClip.trackIndex >= view->trackCount()) {
      continue;
    }
    const double x = sourceClip.startFrame * ppf - horizontalOffset;
    const double width = std::max(1.0, sourceClip.durationFrame * ppf);
    const double trackHeight =
        static_cast<double>(view->trackHeight(sourceClip.trackIndex));
    const double height = std::max(14.0, trackHeight - 6.0);
    const double top = trackTop(sourceClip.trackIndex) +
        (trackHeight - height) * 0.5;
    if (x + width < 0.0 || x > viewportWidth ||
        top + height < 0.0 || top > viewportHeight) {
      continue;
    }
    QColor sourceHighlight(171, 211, 238, 225);
    snapshot.lines.push_back({QPointF(x + 1.0, top + 1.0),
                              QPointF(x + width - 1.0, top + 1.0),
                              sourceHighlight, 2.0f});
    snapshot.lines.push_back({QPointF(x + 1.0, top + height - 1.0),
                              QPointF(x + width - 1.0, top + height - 1.0),
                              sourceHighlight, 2.0f});
    snapshot.lines.push_back({QPointF(x + 1.0, top + 1.0),
                              QPointF(x + 1.0, top + height - 1.0),
                              sourceHighlight, 2.0f});
    snapshot.lines.push_back({QPointF(x + width - 1.0, top + 1.0),
                              QPointF(x + width - 1.0, top + height - 1.0),
                              sourceHighlight, 2.0f});
  }

  // Composition markers are read-only guides, mirroring the Qt painter path:
  // full-height line plus a chapter diamond or plain triangle at the top.
  for (const auto& marker : compositionMarkers) {
    const double x = marker.frame * ppf - horizontalOffset;
    if (x < -8.0 || x > viewportWidth + 8.0) {
      continue;
    }
    QColor color = marker.color.isValid() ? marker.color : QColor(198, 163, 75);
    color.setAlpha(210);
    snapshot.lines.push_back({QPointF(x, 0.0), QPointF(x, viewportHeight),
                              color, 1.0f});
    if (marker.chapter) {
      snapshot.triangles.push_back({QPointF(x, 0.0), QPointF(x - 4.0, 4.0),
                                    QPointF(x, 8.0), color});
      snapshot.triangles.push_back({QPointF(x, 0.0), QPointF(x, 8.0),
                                    QPointF(x + 4.0, 4.0), color});
    } else {
      snapshot.triangles.push_back({QPointF(x, 0.0), QPointF(x - 4.0, 7.0),
                                    QPointF(x + 4.0, 7.0), color});
    }
    if (ppf >= 4.0 && !marker.comment.trimmed().isEmpty()) {
      QColor labelColor = color;
      labelColor.setAlpha(235);
      snapshot.texts.push_back(
          {QPointF(x + 5.0, 18.0),
           ArtifactCore::UniString(marker.comment.trimmed().left(48)),
           labelColor, 10.0f});
    }
  }

    staticCache.valid = true;
    staticCache.ppf = ppf;
    staticCache.hOff = horizontalOffset;
    staticCache.vOff = verticalOffset;
    staticCache.vpW = viewportWidth;
    staticCache.vpH = viewportHeight;
    staticCache.revision = visualRevision;
    staticCache.excludedDragClipId = dragClipId;
    staticCache.keyframePreview = keyframePreview;
    impl_->gpuTimelineWindow_->setStaticSnapshot(std::move(snapshot));
  }

  // Dynamic tail: current-frame keyframe emphasis plus playhead. Runs on
  // every tick and is transferred independently from static geometry.
  const double currentFrame = view->currentFrame();
  const bool dynamicUnchanged =
      impl_->gpuTimelineDynamicValid_ &&
      impl_->gpuTimelineDynamicFrame_ == currentFrame &&
      impl_->gpuTimelineDynamicPpf_ == ppf &&
      impl_->gpuTimelineDynamicHOff_ == horizontalOffset &&
      impl_->gpuTimelineDynamicVOff_ == verticalOffset &&
      impl_->gpuTimelineDynamicVpW_ == viewportWidth &&
      impl_->gpuTimelineDynamicVpH_ == viewportHeight &&
      impl_->gpuTimelineDynamicRevision_ == visualRevision &&
      impl_->gpuTimelineDynamicDragClipId_ == dragClipId &&
      impl_->gpuTimelineDynamicDragStart_ ==
          (hasDragClip ? dragClip.startFrame : 0.0) &&
      impl_->gpuTimelineDynamicDragDuration_ ==
          (hasDragClip ? dragClip.durationFrame : 0.0) &&
      impl_->gpuTimelineDynamicDragTrack_ ==
          (hasDragClip ? dragClip.trackIndex : -1) &&
      impl_->gpuTimelineDynamicKeyframePreview_ == keyframePreview;
  if (dynamicUnchanged) {
    return;
  }
  DiligentTimelineVisualSnapshot snapshot;
  snapshot.generation = ++impl_->gpuTimelineSnapshotGeneration_;
  snapshot.background = QColor(35, 39, 43);
  // Keep the per-tick dynamic buffers bounded in the common case.
  snapshot.rects.reserve(hasDragClip ? 1 : 0);
  snapshot.lines.reserve(hasDragClip ? 8 : 4);
  snapshot.triangles.reserve(10);
  snapshot.texts.reserve(hasDragClip ? 1 : 0);
  const QColor selectedKeyDynamic(228, 173, 83);
  if (hasDragClip && dragClip.trackIndex >= 0 &&
      dragClip.trackIndex < view->trackCount()) {
    const double x = dragClip.startFrame * ppf - horizontalOffset;
    const double width = std::max(1.0, dragClip.durationFrame * ppf);
    const bool relationship =
        dragClip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::Transition ||
        dragClip.kind == ArtifactTimelineTrackPainterView::TrackClipVisual::Kind::GroupContainer;
    const double trackHeight =
        static_cast<double>(view->trackHeight(dragClip.trackIndex));
    const double height = relationship
        ? std::min(16.0, std::max(10.0, trackHeight - 8.0))
        : std::max(14.0, trackHeight - 6.0);
    const double top = trackTop(dragClip.trackIndex) + (trackHeight - height) * 0.5;
    if (x + width >= 0.0 && x <= viewportWidth &&
        top + height >= 0.0 && top <= viewportHeight) {
      const QColor fill = dragClip.selected ? QColor(39, 104, 169)
                                            : dragClip.fillColor;
      QColor edge(171, 211, 238, 235);
      snapshot.rects.push_back({QRectF(x, top, width, height), fill});
      snapshot.lines.push_back({QPointF(x, top + 0.5),
                                QPointF(x + width, top + 0.5), edge, 1.5f});
      snapshot.lines.push_back({QPointF(x, top + height - 0.5),
                                QPointF(x + width, top + height - 0.5), edge, 1.5f});
      snapshot.lines.push_back({QPointF(x, top), QPointF(x, top + height), edge, 1.5f});
      snapshot.lines.push_back({QPointF(x + width, top),
                                QPointF(x + width, top + height), edge, 1.5f});
      if (!dragClip.title.isEmpty() && width >= 30.0 && height >= 14.0) {
        snapshot.texts.push_back({QPointF(x + 9.0, top + height * 0.69),
                                  ArtifactCore::UniString(dragClip.title),
                                  QColor(242, 246, 250), 10.5f});
      }
    }
  }
  for (const auto& marker : keyframeMarkers) {
    const bool dynamicSelected = keyframePreview && marker.selected;
    if (!dynamicSelected && marker.selected) {
      continue;
    }
    if (!dynamicSelected && std::abs(marker.frame - currentFrame) >= 0.05) {
      continue;
    }
    if (marker.trackIndex < 0 || marker.trackIndex >= view->trackCount()) {
      continue;
    }
    const double x = marker.frame * ppf - horizontalOffset;
    const double y = trackTop(marker.trackIndex) +
                     view->trackHeight(marker.trackIndex) * 0.5;
    constexpr double radius = 4.0;
    if (x < -radius || x > viewportWidth + radius ||
        y < -radius || y > viewportHeight + radius) {
      continue;
    }
    snapshot.triangles.push_back({QPointF(x, y - radius),
                                  QPointF(x + radius, y),
                                  QPointF(x, y + radius), selectedKeyDynamic});
    snapshot.triangles.push_back({QPointF(x, y - radius),
                                  QPointF(x, y + radius),
                                  QPointF(x - radius, y), selectedKeyDynamic});
    QColor outline(245, 245, 245, 230);
    snapshot.lines.push_back({QPointF(x, y - radius),
                              QPointF(x + radius, y), outline, 1.0f});
    snapshot.lines.push_back({QPointF(x + radius, y),
                              QPointF(x, y + radius), outline, 1.0f});
    snapshot.lines.push_back({QPointF(x, y + radius),
                              QPointF(x - radius, y), outline, 1.0f});
    snapshot.lines.push_back({QPointF(x - radius, y),
                              QPointF(x, y - radius), outline, 1.0f});
  }

  const double playheadX = currentFrame * ppf - horizontalOffset;
  // Keep the GPU marker close to the adopted low silver Precision Blade.
  snapshot.triangles.push_back({QPointF(playheadX - 7.0, 0.0),
                                QPointF(playheadX + 7.0, 0.0),
                                QPointF(playheadX, 10.0), playheadCapColor});
  snapshot.triangles.push_back({QPointF(playheadX - 1.5, 1.0),
                                QPointF(playheadX + 1.5, 1.0),
                                QPointF(playheadX, 10.0), playheadColor});
  snapshot.lines.push_back({QPointF(playheadX, 0.0),
                            QPointF(playheadX, viewportHeight),
                            playheadColor, 2.0f});
  impl_->gpuTimelineDynamicValid_ = true;
  impl_->gpuTimelineDynamicFrame_ = currentFrame;
  impl_->gpuTimelineDynamicPpf_ = ppf;
  impl_->gpuTimelineDynamicHOff_ = horizontalOffset;
  impl_->gpuTimelineDynamicVOff_ = verticalOffset;
  impl_->gpuTimelineDynamicVpW_ = viewportWidth;
  impl_->gpuTimelineDynamicVpH_ = viewportHeight;
  impl_->gpuTimelineDynamicRevision_ = visualRevision;
  impl_->gpuTimelineDynamicDragClipId_ = dragClipId;
  impl_->gpuTimelineDynamicDragStart_ = hasDragClip ? dragClip.startFrame : 0.0;
  impl_->gpuTimelineDynamicDragDuration_ =
      hasDragClip ? dragClip.durationFrame : 0.0;
  impl_->gpuTimelineDynamicDragTrack_ = hasDragClip ? dragClip.trackIndex : -1;
  impl_->gpuTimelineDynamicKeyframePreview_ = keyframePreview;
  impl_->gpuTimelineWindow_->setDynamicSnapshot(std::move(snapshot));
}

void ArtifactTimelineWidget::setGpuTimelinePreviewEnabled(const bool enabled)
{
  if (!impl_ || !impl_->timelineModeStack_ || !impl_->timelineGpuPage_ ||
      !impl_->timelinePainterPage_) {
    return;
  }
  if (!enabled) {
    impl_->gpuTimelinePreviewEnabled_ = false;
    // Force a fresh dynamic lane when the GPU page is enabled again.  The
    // render window may have recreated its device or swap chain meanwhile.
    impl_->gpuTimelineDynamicValid_ = false;
    if (!impl_->graphEditorVisible_) {
      impl_->timelineModeStack_->setCurrentWidget(impl_->timelinePainterPage_);
    }
    if (impl_->rightPanel_) {
      setTimelineRightPanelPlayheadOverlayEnabled(
          impl_->rightPanel_, !impl_->graphEditorVisible_);
    }
    return;
  }

  impl_->gpuTimelinePreviewEnabled_ = true;
  syncGpuTimelineSnapshot();
  impl_->timelineModeStack_->setCurrentWidget(impl_->timelineGpuPage_);
  if (!impl_->gpuTimelineWindow_->initialize()) {
    impl_->timelineModeStack_->setCurrentWidget(impl_->timelinePainterPage_);
    impl_->gpuTimelinePreviewEnabled_ = false;
    return;
  }
  if (impl_->rightPanel_) {
    setTimelineRightPanelPlayheadOverlayEnabled(impl_->rightPanel_, false);
  }
  syncGpuTimelineSnapshot();
}

bool ArtifactTimelineWidget::gpuTimelinePreviewEnabled() const
{
  return impl_ && impl_->gpuTimelinePreviewEnabled_;
}

bool ArtifactTimelineWidget::gpuTimelinePreviewReady() const
{
  return impl_ && impl_->gpuTimelineWindow_ &&
         impl_->gpuTimelineWindow_->isGpuReady();
}

double ArtifactTimelineWidget::currentFrame() const
{
  return impl_ ? impl_->currentFrame_ : 0.0;
}

void ArtifactTimelineWidget::setCurrentFrameForAll(double frame)
{
  if (!impl_) return;
  const double finiteFrame = std::isfinite(frame) ? frame : 0.0;
  const double clamped = std::clamp(
      finiteFrame, 0.0, static_cast<double>(std::numeric_limits<int>::max()));
  impl_->currentFrame_ = clamped;
  if (impl_->timelineLabel_) {
    impl_->timelineLabel_->setCurrentFrame(
        static_cast<int>(std::llround(clamped)));
  }
  if (impl_->timeCodeWidget_) {
    const qint64 roundedFrame = static_cast<qint64>(std::llround(clamped));
    const qint64 safeFrame = std::clamp<qint64>(
        roundedFrame, std::numeric_limits<int>::min(),
        std::numeric_limits<int>::max());
    impl_->timeCodeWidget_->updateTimeCode(static_cast<int>(safeFrame));
  }
  if (impl_->painterTrackView_) {
    impl_->painterTrackView_->setCurrentFrame(clamped);
    // Keep the playhead visible after seeking from the header, scrub bar,
    // keyboard, or playback. Only adjust the horizontal view when the
    // playhead has actually crossed the viewport edge, preserving the user's
    // current scroll position during ordinary in-view movement.
    const double ppf = std::max(0.001, impl_->painterTrackView_->pixelsPerFrame());
    const double playheadX = clamped * ppf -
                             impl_->painterTrackView_->horizontalOffset();
    constexpr double kFollowMargin = 24.0;
    // Mirrors the playback-timer follow test. Without the lower bound a
    // narrow or not-yet-laid-out view makes width() - kFollowMargin negative,
    // so every seek looks like an out-of-viewport jump and the whole content
    // slides on each call.
    const double followX = std::max(
        kFollowMargin,
        static_cast<double>(impl_->painterTrackView_->width()) - kFollowMargin);
    if (playheadX < kFollowMargin || playheadX > followX) {
      const double targetX = playheadX < kFollowMargin ? kFollowMargin : followX;
      const double targetOffset = clamped * ppf - targetX;
      syncTimelineHorizontalOffset(std::max(0.0, targetOffset));
    }
  }
  if (impl_->scrubBar_) {
    const int clampedInt = std::max(0, static_cast<int>(std::llround(clamped)));
    impl_->scrubBar_->setCurrentFrame(FramePosition(clampedInt));
    impl_->scrubBar_->setVisualFrame(clamped);
  }
  if (impl_->navigator_) {
    impl_->navigator_->setCurrentFrame(clamped);
  }
  if (impl_->workArea_) {
    impl_->workArea_->setCurrentFrame(static_cast<float>(clamped));
  }
  syncGpuTimelineSnapshot();
  if (impl_->curveEditor_) {
    impl_->curveEditor_->setCurrentFrame(
        static_cast<int64_t>(std::llround(clamped)));
  }
  if (impl_->graphEditorVisible_) {
    syncGpuCurveSnapshot();
  }
}

void ArtifactTimelineWidget::syncPlayheadOverlay()
{
  if (!impl_ || !impl_->painterTrackView_) {
    return;
  }
  const double frame = std::max(0.0, impl_->currentFrame_);

  if (impl_->navigator_) {
    impl_->navigator_->setCurrentFrame(frame);
  }
  if (impl_->workArea_) {
    impl_->workArea_->setTotalFrames(
        static_cast<float>(std::max(1.0, impl_->painterTrackView_->durationFrames())));
    impl_->workArea_->setCurrentFrame(static_cast<float>(frame));
  }

  if (impl_->rightPanel_) {
    const bool overlayEnabled =
        !impl_->graphEditorVisible_ && !impl_->gpuTimelinePreviewEnabled_;
    setTimelineRightPanelPlayheadOverlayEnabled(impl_->rightPanel_, overlayEnabled);
    if (overlayEnabled) {
      syncTimelineRightPanelPlayheadOverlay(impl_->rightPanel_);
    }
  }
}

 void ArtifactTimelineWidget::jumpToSearchHit(int step)
 {
  if (!impl_ || step == 0) {
    return;
  }

  if (impl_->searchResultLayerIds_.isEmpty()) {
   updateSearchState();
  }
  if (impl_->searchResultLayerIds_.isEmpty()) {
    return;
  }

  int currentIndex = -1;
  ArtifactAbstractLayerPtr currentLayer;
  if (auto *app = ArtifactApplicationManager::instance()) {
   if (auto *selection = app->layerSelectionManager()) {
    currentLayer = selection->currentLayer();
   }
  }
  if (currentLayer) {
   currentIndex = impl_->searchResultLayerIds_.indexOf(currentLayer->id());
  }
  if (currentIndex < 0 && impl_->searchResultIndex_ >= 0 &&
      impl_->searchResultIndex_ < impl_->searchResultLayerIds_.size()) {
   currentIndex = impl_->searchResultIndex_;
  }
  if (currentIndex < 0) {
   currentIndex = step > 0 ? -1 : 0;
  }

  const int count = impl_->searchResultLayerIds_.size();
  const int nextIndex = (currentIndex + step + count) % count;
  const LayerID nextLayerId = impl_->searchResultLayerIds_.value(nextIndex);
  if (nextLayerId.isNil()) {
   return;
  }

  impl_->searchResultIndex_ = nextIndex;
  if (auto* svc = ArtifactProjectService::instance()) {
    svc->selectLayer(nextLayerId);
  }
  // Keep search navigation visible even when selection refresh is coalesced.
  if (impl_->layerTimelinePanel_) {
    impl_->layerTimelinePanel_->scrollToLayer(nextLayerId);
  }
}

void ArtifactTimelineWidget::jumpToKeyframeHit(int step)
{
  if (!impl_ || step == 0) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto *svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return;
  }

  ArtifactLayerSelectionManager *selectionManager = nullptr;
  if (auto *app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }

  const auto frames = collectSelectedKeyframeFrames(composition, selectionManager);
  if (frames.isEmpty()) {
    return;
  }

  const qint64 currentFrame =
      static_cast<qint64>(std::llround(std::max(0.0, impl_->currentFrame_)));
  int currentIndex = -1;
  for (int i = 0; i < frames.size(); ++i) {
    if (frames[i] == currentFrame) {
      currentIndex = i;
      break;
    }
    if (frames[i] < currentFrame) {
      currentIndex = i;
    }
  }
  const int count = frames.size();
  if (currentIndex < 0) {
    currentIndex = step > 0 ? -1 : count;
  }

  const int nextIndex = (currentIndex + step + count) % count;
  const qint64 targetFrame = frames.value(nextIndex, currentFrame);
  if (targetFrame < 0) {
    return;
  }

  setCurrentFrameForAll(static_cast<double>(targetFrame));
  if (impl_->painterTrackView_) {
    const double ppf = std::max(0.01, impl_->painterTrackView_->pixelsPerFrame());
    const double centeredOffset = std::max(
        0.0, static_cast<double>(targetFrame) * ppf -
                static_cast<double>(impl_->painterTrackView_->width()) * 0.5);
    syncTimelineHorizontalOffset(centeredOffset);
  }
  updateKeyframeState();
}

void ArtifactTimelineWidget::jumpToFirstKeyframe()
{
  if (!impl_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto* svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return;
  }

  ArtifactLayerSelectionManager* selectionManager = nullptr;
  if (auto* app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }
  const auto frames = collectSelectedKeyframeFrames(composition, selectionManager);
  if (frames.isEmpty()) {
    return;
  }

  const qint64 targetFrame = frames.front();
  setCurrentFrameForAll(static_cast<double>(targetFrame));
  if (impl_->painterTrackView_) {
    const double ppf = std::max(0.01, impl_->painterTrackView_->pixelsPerFrame());
    const double centeredOffset = std::max(
        0.0, static_cast<double>(targetFrame) * ppf -
                static_cast<double>(impl_->painterTrackView_->width()) * 0.5);
    syncTimelineHorizontalOffset(centeredOffset);
  }
  updateKeyframeState();
}

void ArtifactTimelineWidget::jumpToLastKeyframe()
{
  if (!impl_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto* svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return;
  }

  ArtifactLayerSelectionManager* selectionManager = nullptr;
  if (auto* app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }
  const auto frames = collectSelectedKeyframeFrames(composition, selectionManager);
  if (frames.isEmpty()) {
    return;
  }

  const qint64 targetFrame = frames.back();
  setCurrentFrameForAll(static_cast<double>(targetFrame));
  if (impl_->painterTrackView_) {
    const double ppf = std::max(0.01, impl_->painterTrackView_->pixelsPerFrame());
    const double centeredOffset = std::max(
        0.0, static_cast<double>(targetFrame) * ppf -
                static_cast<double>(impl_->painterTrackView_->width()) * 0.5);
    syncTimelineHorizontalOffset(centeredOffset);
  }
  updateKeyframeState();
}

void ArtifactTimelineWidget::addKeyframeAtPlayhead()
{
  if (!impl_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto* svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return;
  }

  ArtifactLayerSelectionManager* selectionManager = nullptr;
  if (auto* app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }

  auto layers = selectedTimelineLayers(selectionManager);
  if (layers.isEmpty() && selectionManager && selectionManager->currentLayer()) {
    layers.push_back(selectionManager->currentLayer());
  }
  if (layers.isEmpty()) {
    return;
  }

  const qint64 frame = static_cast<qint64>(std::llround(currentFrame()));
  const auto selectedMarkers =
      impl_->painterTrackView_
          ? impl_->painterTrackView_->selectedKeyframeMarkers()
          : QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>{};
   const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> noMarkers;
   const auto& allMarkers =
       impl_->painterTrackView_
           ? impl_->painterTrackView_->keyframeMarkersView()
           : noMarkers;
   const QString focusedPropertyPath = selectedPropertyPathForKeyPattern(
       impl_->layerTimelinePanel_, allMarkers, selectedMarkers);
   const auto refs =
       collectContextualKeyframePropertyRefs(layers, focusedPropertyPath);
   const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
  bool changed = false;
  if (!focusedPropertyPath.trimmed().isEmpty()) {
    for (const auto& ref : refs) {
      const auto layer = composition->layerById(ref.layerId);
      changed |= applyKeyframeEditAtFrame(composition, layer, ref.propertyPath,
                                          frame, false);
    }
  } else {
    for (const auto& layer : layers) {
      changed |= applyKeyframeEditAtFrame(composition, layer, frame, false);
    }
  }
  if (changed) {
    const auto afterSnapshots = captureKeyframePropertySnapshots(composition, refs);
    bool undoAccepted = true;
    if (auto* mgr = UndoManager::instance()) {
      QPointer<ArtifactTimelineWidget> self(this);
      undoAccepted = mgr->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
          QStringLiteral("Add Keyframe at Playhead"),
          TimelineKeyframeSnapshotCommand::Operation{
          [self, composition, afterSnapshots]() {
            const bool applied =
                applyKeyframePropertySnapshots(composition, afterSnapshots);
            if (!self) {
              return applied;
            }
            self->refreshTracks();
            self->updateKeyframeState();
            self->updateSelectionState();
            return applied;
          }},
          TimelineKeyframeSnapshotCommand::Operation{
          [self, composition, beforeSnapshots]() {
            const bool applied =
                applyKeyframePropertySnapshots(composition, beforeSnapshots);
            if (!self) {
              return applied;
            }
            self->refreshTracks();
            self->updateKeyframeState();
            self->updateSelectionState();
            return applied;
          }}));
      if (!undoAccepted) {
        applyKeyframePropertySnapshots(composition, beforeSnapshots);
      }
    }
    if (!undoAccepted) {
      refreshTracks();
      updateKeyframeState();
      updateSelectionState();
      timelineDebugMessage(
          QStringLiteral("Unable to record the added keyframe at F%1").arg(frame));
      return;
    }
    updateKeyframeState();
    timelineDebugMessage(
        QStringLiteral("Added keyframe at F%1 for %2 layer(s)")
            .arg(frame)
            .arg(layers.size()));
  }
}

void ArtifactTimelineWidget::removeKeyframeAtPlayhead()
{
  if (!impl_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto* svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return;
  }

  ArtifactLayerSelectionManager* selectionManager = nullptr;
  if (auto* app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }

  auto layers = selectedTimelineLayers(selectionManager);
  if (layers.isEmpty() && selectionManager && selectionManager->currentLayer()) {
    layers.push_back(selectionManager->currentLayer());
  }
  if (layers.isEmpty()) {
    return;
  }

  const qint64 frame = static_cast<qint64>(std::llround(std::max(0.0, impl_->currentFrame_)));
  const auto selectedMarkers =
      impl_->painterTrackView_
          ? impl_->painterTrackView_->selectedKeyframeMarkers()
          : QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual>{};
   const QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> noMarkers;
   const auto& allMarkers =
       impl_->painterTrackView_
           ? impl_->painterTrackView_->keyframeMarkersView()
           : noMarkers;
   const QString focusedPropertyPath = selectedPropertyPathForKeyPattern(
       impl_->layerTimelinePanel_, allMarkers, selectedMarkers);
   const auto refs =
       collectContextualKeyframePropertyRefs(layers, focusedPropertyPath);
   const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
  bool changed = false;
  if (!focusedPropertyPath.trimmed().isEmpty()) {
    for (const auto& ref : refs) {
      const auto layer = composition->layerById(ref.layerId);
      changed |= applyKeyframeEditAtFrame(composition, layer, ref.propertyPath,
                                          frame, true);
    }
  } else {
    for (const auto& layer : layers) {
      changed |= applyKeyframeEditAtFrame(composition, layer, frame, true);
    }
  }
  if (changed) {
    const auto afterSnapshots = captureKeyframePropertySnapshots(composition, refs);
    bool undoAccepted = true;
    if (auto* mgr = UndoManager::instance()) {
      QPointer<ArtifactTimelineWidget> self(this);
      undoAccepted = mgr->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
          QStringLiteral("Remove Keyframe at Playhead"),
          TimelineKeyframeSnapshotCommand::Operation{
          [self, composition, afterSnapshots]() {
            const bool applied =
                applyKeyframePropertySnapshots(composition, afterSnapshots);
            if (!self) {
              return applied;
            }
            self->refreshTracks();
            self->updateKeyframeState();
            self->updateSelectionState();
            return applied;
          }},
          TimelineKeyframeSnapshotCommand::Operation{
          [self, composition, beforeSnapshots]() {
            const bool applied =
                applyKeyframePropertySnapshots(composition, beforeSnapshots);
            if (!self) {
              return applied;
            }
            self->refreshTracks();
            self->updateKeyframeState();
            self->updateSelectionState();
            return applied;
          }}));
      if (!undoAccepted) {
        applyKeyframePropertySnapshots(composition, beforeSnapshots);
      }
    }
    if (!undoAccepted) {
      refreshTracks();
      updateKeyframeState();
      updateSelectionState();
      timelineDebugMessage(
          QStringLiteral("Unable to record the removed keyframe at F%1").arg(frame));
      return;
    }
    updateKeyframeState();
    timelineDebugMessage(
        QStringLiteral("Removed keyframe at F%1 for %2 layer(s)")
            .arg(frame)
            .arg(layers.size()));
  }
}

void ArtifactTimelineWidget::applyInterpolationToSelectedKeyframes(
    const ArtifactCore::InterpolationType type)
{
  if (!impl_ || !impl_->painterTrackView_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto* svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return;
  }

  const auto markers = impl_->painterTrackView_->selectedKeyframeMarkers();
  if (markers.isEmpty()) {
    return;
  }

  const int applied = applyInterpolationToSelectedKeyframesImpl(composition, markers, type);
  if (applied <= 0) {
    return;
  }

  refreshTracks();
  updateKeyframeState();
  timelineDebugMessage(
      QStringLiteral("Applied %1 interpolation to %2 %3")
          .arg(interpolationTypeLabel(type))
          .arg(applied)
          .arg(applied == 1 ? QStringLiteral("keyframe")
                            : QStringLiteral("keyframes")));
}

void ArtifactTimelineWidget::selectAllKeyframes()
{
  if (!impl_ || !impl_->painterTrackView_) {
    return;
  }
  impl_->painterTrackView_->selectAllKeyframeMarkers();
  updateKeyframeState();
}

void ArtifactTimelineWidget::reverseSelectedKeyframes()
{
  if (!impl_ || !impl_->painterTrackView_) {
    return;
  }
  if (impl_->painterTrackView_->reverseSelectedKeyframeMarkers()) {
    updateKeyframeState();
    updateSelectionState();
  }
}

void ArtifactTimelineWidget::nudgeSelectedKeyframes(const int frameDelta)
{
  if (!impl_ || frameDelta == 0 || !impl_->painterTrackView_) return;
  const auto markers = impl_->painterTrackView_->selectedKeyframeMarkers();
  if (markers.isEmpty()) return;
  QVector<ArtifactTimelineTrackPainterView::KeyframeMarkerVisual> ordered = markers;
  std::sort(ordered.begin(), ordered.end(),
            [frameDelta](const auto& left, const auto& right) {
              return frameDelta > 0 ? left.frame > right.frame
                                     : left.frame < right.frame;
            });
  for (const auto& marker : ordered) {
    ArtifactCore::globalEventBus().publish<TimelineKeyframeMoveRequestedEvent>(
        TimelineKeyframeMoveRequestedEvent{
            marker.layerId.toString(), marker.propertyPath,
            static_cast<qint64>(std::llround(marker.frame)),
            static_cast<qint64>(std::llround(marker.frame)) + frameDelta});
  }
}

void ArtifactTimelineWidget::moveSelectedLayerStartToCurrentFrame()
{
  if (!impl_) return;
  const auto comp = safeCompositionLookup(impl_->compositionId_);
  auto* selection = ArtifactApplicationManager::instance()
      ? ArtifactApplicationManager::instance()->layerSelectionManager() : nullptr;
  if (!comp || !selection) return;
  const qint64 frame = comp->framePosition().framePosition();
  auto layers = selection->selectedLayers();
  if (layers.isEmpty() && selection->currentLayer()) layers.insert(selection->currentLayer());
  auto macro = std::make_unique<MacroUndoCommand>(QStringLiteral("Move Layer Start"));
  for (const auto& layer : layers) {
    if (!layer || layer->isTimingLocked()) continue;
    macro->addChild(std::make_unique<MoveLayerToFrameCommand>(
        impl_->compositionId_, layer->id(), frame,
        captureTimelineLayerStateSnapshots(comp, {layer})));
  }
  if (auto* manager = UndoManager::instance()) manager->push(std::move(macro));
}

void ArtifactTimelineWidget::moveSelectedLayerEndToCurrentFrame()
{
  if (!impl_) return;
  const auto comp = safeCompositionLookup(impl_->compositionId_);
  auto* selection = ArtifactApplicationManager::instance()
      ? ArtifactApplicationManager::instance()->layerSelectionManager() : nullptr;
  if (!comp || !selection) return;
  const qint64 frame = comp->framePosition().framePosition();
  auto layers = selection->selectedLayers();
  if (layers.isEmpty() && selection->currentLayer()) layers.insert(selection->currentLayer());
  auto macro = std::make_unique<MacroUndoCommand>(QStringLiteral("Move Layer End"));
  for (const auto& layer : layers) {
    if (!layer || layer->isTimingLocked()) continue;
    const qint64 duration = std::max<qint64>(1, layer->outPoint().framePosition() -
                                                layer->inPoint().framePosition());
    macro->addChild(std::make_unique<MoveLayerToFrameCommand>(
        impl_->compositionId_, layer->id(), frame - duration,
        captureTimelineLayerStateSnapshots(comp, {layer})));
  }
  if (auto* manager = UndoManager::instance()) manager->push(std::move(macro));
}

void ArtifactTimelineWidget::trimSelectedLayerInToCurrentFrame()
{
  if (!impl_) return;
  const auto comp = safeCompositionLookup(impl_->compositionId_);
  auto* selection = ArtifactApplicationManager::instance()
      ? ArtifactApplicationManager::instance()->layerSelectionManager() : nullptr;
  if (!comp || !selection) return;
  const qint64 frame = comp->framePosition().framePosition();
  auto layers = selection->selectedLayers();
  if (layers.isEmpty() && selection->currentLayer()) layers.insert(selection->currentLayer());
  auto macro = std::make_unique<MacroUndoCommand>(QStringLiteral("Trim Layer In"));
  for (const auto& layer : layers) {
    if (!layer || layer->isTimingLocked()) continue;
    const qint64 duration = layer->outPoint().framePosition() - frame;
    if (duration < 1) continue;
    macro->addChild(std::make_unique<TrimLayerToFrameCommand>(
        impl_->compositionId_, layer->id(), frame, duration,
        captureTimelineLayerStateSnapshots(comp, {layer})));
  }
  if (auto* manager = UndoManager::instance()) manager->push(std::move(macro));
}

void ArtifactTimelineWidget::trimSelectedLayerOutToCurrentFrame()
{
  if (!impl_) return;
  const auto comp = safeCompositionLookup(impl_->compositionId_);
  auto* selection = ArtifactApplicationManager::instance()
      ? ArtifactApplicationManager::instance()->layerSelectionManager() : nullptr;
  if (!comp || !selection) return;
  const qint64 frame = comp->framePosition().framePosition();
  auto layers = selection->selectedLayers();
  if (layers.isEmpty() && selection->currentLayer()) layers.insert(selection->currentLayer());
  auto macro = std::make_unique<MacroUndoCommand>(QStringLiteral("Trim Layer Out"));
  for (const auto& layer : layers) {
    if (!layer || layer->isTimingLocked()) continue;
    const qint64 start = layer->inPoint().framePosition();
    const qint64 duration = frame - start;
    if (duration < 1) continue;
    macro->addChild(std::make_unique<TrimLayerToFrameCommand>(
        impl_->compositionId_, layer->id(), start, duration,
        captureTimelineLayerStateSnapshots(comp, {layer})));
  }
  if (auto* manager = UndoManager::instance()) manager->push(std::move(macro));
}

void ArtifactTimelineWidget::deleteSelectedLayerAnimation()
{
  if (!impl_) return;
  const auto comp = safeCompositionLookup(impl_->compositionId_);
  auto* selection = ArtifactApplicationManager::instance()
      ? ArtifactApplicationManager::instance()->layerSelectionManager() : nullptr;
  if (!comp || !selection) return;
  auto layers = selection->selectedLayers();
  if (layers.isEmpty() && selection->currentLayer()) layers.insert(selection->currentLayer());
  auto macro = std::make_unique<MacroUndoCommand>(QStringLiteral("Delete Animation"));
  for (const auto& layer : layers) {
    if (!layer || layer->isTimingLocked() || collectAnimatablePropertyRefs({layer}).isEmpty())
      continue;
    macro->addChild(std::make_unique<DeleteLayerAnimationCommand>(
        impl_->compositionId_, layer->id(),
        captureTimelineLayerStateSnapshots(comp, {layer})));
  }
  if (auto* manager = UndoManager::instance()) manager->push(std::move(macro));
}

void ArtifactTimelineWidget::distributeSelectedKeyframesEvenly()
{
  if (!impl_ || !impl_->painterTrackView_) return;
  impl_->painterTrackView_->distributeSelectedKeyframeMarkersEvenly();
}

void ArtifactTimelineWidget::reverseAllKeyframesInCurrentLayer()
{
  if (!impl_ || !impl_->painterTrackView_) {
    return;
  }
  if (impl_->painterTrackView_->reverseAllKeyframesInCurrentLayer()) {
    updateKeyframeState();
    updateSelectionState();
  }
}

void ArtifactTimelineWidget::reverseAllKeyframesInSelectedLayers()
{
  if (!impl_ || !impl_->painterTrackView_) {
    return;
  }
  if (impl_->painterTrackView_->reverseAllKeyframesInSelectedLayers()) {
    updateKeyframeState();
    updateSelectionState();
  }
}

void ArtifactTimelineWidget::reverseAllKeyframesInComposition()
{
  if (!impl_ || !impl_->painterTrackView_) {
    return;
  }
  if (impl_->painterTrackView_->reverseAllKeyframesInComposition()) {
    updateKeyframeState();
    updateSelectionState();
  }
}

void ArtifactTimelineWidget::copySelectedKeyframes()
{
  if (!impl_ || !impl_->painterTrackView_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto* svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return;
  }

  auto markers = impl_->painterTrackView_->selectedKeyframeMarkers();
  if (markers.isEmpty()) {
    const auto hovered = impl_->painterTrackView_->hoveredKeyframeMarker();
    if (hovered.trackIndex >= 0) {
      markers.push_back(hovered);
    }
  }
  const QJsonArray keyframes = serializeSelectedKeyframes(composition, markers);
  if (keyframes.isEmpty()) {
    return;
  }

  const QString layerId = markers.isEmpty() ? QString() : markers.front().layerId.toString();
  ClipboardManager::instance().copyKeyframes(QStringLiteral("timeline"), keyframes, layerId);
  timelineDebugMessage(
      QStringLiteral("Copied %1 %2 to clipboard")
          .arg(keyframes.size())
          .arg(keyframes.size() == 1 ? QStringLiteral("keyframe")
                                     : QStringLiteral("keyframes")));
}

void ArtifactTimelineWidget::convertSelectedKeyframesToAutomationClip()
{
  if (!impl_ || !impl_->painterTrackView_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto* svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return;
  }

  auto markers = impl_->painterTrackView_->selectedKeyframeMarkers();
  if (markers.isEmpty()) {
    const auto hovered = impl_->painterTrackView_->hoveredKeyframeMarker();
    if (hovered.trackIndex >= 0) {
      markers.push_back(hovered);
    }
  }
  if (markers.isEmpty()) {
    return;
  }

  const double fps = timelineFrameRateFallback(composition);
  if (!(fps > 0.0)) {
    return;
  }

  // Group selected markers by (layer, property) so each curve becomes one clip.
  QHash<QString, QVector<qint64>> framesByGroup;
  QHash<QString, ArtifactCore::LayerID> layerByGroup;
  QHash<QString, QString> pathByGroup;
  for (const auto& marker : markers) {
    const qint64 frame = static_cast<qint64>(std::llround(marker.frame));
    const QString key =
        QStringLiteral("%1|%2").arg(marker.layerId.toString(), marker.propertyPath);
    framesByGroup[key].push_back(frame);
    layerByGroup.insert(key, marker.layerId);
    pathByGroup.insert(key, marker.propertyPath);
  }

  int created = 0;
  int skipped = 0;
  auto* undo = UndoManager::instance();
  for (auto it = framesByGroup.constBegin(); it != framesByGroup.constEnd(); ++it) {
    const auto layerId = layerByGroup.value(it.key());
    const QString path = pathByGroup.value(it.key());
    const auto layer = composition->layerById(layerId);
    if (!layer || path.trimmed().isEmpty() || it.value().isEmpty() || !undo) {
      ++skipped;
      continue;
    }
    qint64 first = it.value().front();
    qint64 last = it.value().front();
    for (const qint64 frame : it.value()) {
      first = std::min(first, frame);
      last = std::max(last, frame);
    }
    const auto before = layer->automationClipInstances();
    const std::uint32_t patternId = composition->createAutomationClipFromLayerKeys(
        layerId, path, static_cast<double>(first) / fps,
        static_cast<double>(last) / fps, path);
    if (patternId == 0) {
      ++skipped;
      continue;
    }
    const auto* pattern = composition->findAutomationClipPattern(patternId);
    if (!pattern) {
      ++skipped;
      continue;
    }
    const ArtifactCore::AutomationClipPattern createdPattern = *pattern;
    const auto after = layer->automationClipInstances();
    // Revert to before-state; push() performs the initial redo (apply).
    composition->removeAutomationClipPattern(patternId);
    layer->setAutomationClipInstances(before);
    auto command = std::make_unique<LayerAutomationClipInstancesCommand>(
        layer, before, after, QStringLiteral("Convert to Automation Clip"));
    command->setCreatedPattern(
        composition->id().toString(), createdPattern);
    if (!undo->push(std::move(command))) {
      ++skipped;
      continue;
    }
    ++created;
  }

  if (created > 0) {
    refreshTracks();
    refreshCurveEditorTracks();
    updateKeyframeState();
    updateSelectionState();
  }
  timelineDebugMessage(
      QStringLiteral("Converted %1 curve%2 to automation clips%3")
          .arg(created)
          .arg(created == 1 ? QString() : QStringLiteral("s"))
          .arg(skipped > 0 ? QStringLiteral(" (%1 skipped)").arg(skipped)
                           : QString()));
}

bool ArtifactTimelineWidget::saveKeyframeSnippet(const QString& name)
{
  const QString normalizedName = name.trimmed();
  if (normalizedName.isEmpty() || !impl_ || !impl_->painterTrackView_) {
    return false;
  }
  auto composition = ArtifactProjectService::instance()
      ? ArtifactProjectService::instance()->currentComposition().lock()
      : ArtifactCompositionPtr{};
  if (!composition) {
    return false;
  }
  auto markers = impl_->painterTrackView_->selectedKeyframeMarkers();
  if (markers.isEmpty()) {
    const auto hovered = impl_->painterTrackView_->hoveredKeyframeMarker();
    if (hovered.trackIndex >= 0) {
      markers.push_back(hovered);
    }
  }
  const QJsonArray snapshot = serializeSelectedKeyframes(composition, markers);
  if (snapshot.isEmpty()) {
    return false;
  }
  impl_->keyframeSnippets_.insert(normalizedName, snapshot);
  timelineDebugMessage(
      QStringLiteral("Saved keyframe snippet: %1 (%2 keyframes)")
          .arg(normalizedName)
          .arg(snapshot.size()));
  return true;
}

bool ArtifactTimelineWidget::applyKeyframeSnippet(const QString& name)
{
  if (!impl_) {
    return false;
  }
  const auto it = impl_->keyframeSnippets_.constFind(name.trimmed());
  if (it == impl_->keyframeSnippets_.cend() || it->isEmpty()) {
    return false;
  }
  ClipboardManager::instance().copyKeyframes(
      QStringLiteral("timeline-snippet"), *it, QString());
  pasteKeyframesAtPlayhead();
  timelineDebugMessage(
      QStringLiteral("Applied keyframe snippet: %1").arg(name.trimmed()));
  return true;
}

bool ArtifactTimelineWidget::removeKeyframeSnippet(const QString& name)
{
  if (!impl_) {
    return false;
  }
  const QString normalizedName = name.trimmed();
  if (normalizedName.isEmpty() || !impl_->keyframeSnippets_.contains(normalizedName)) {
    return false;
  }
  impl_->keyframeSnippets_.remove(normalizedName);
  return true;
}

void ArtifactTimelineWidget::copySelectedKeyframeEasing()
{
  if (!impl_ || !impl_->painterTrackView_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto* svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return;
  }

  auto markers = impl_->painterTrackView_->selectedKeyframeMarkers();
  if (markers.isEmpty()) {
    const auto hovered = impl_->painterTrackView_->hoveredKeyframeMarker();
    if (hovered.trackIndex >= 0) {
      markers.push_back(hovered);
    }
  }
  const QJsonArray easing = serializeSelectedKeyframeEasing(composition, markers);
  if (easing.isEmpty()) {
    return;
  }

  const QString layerId = markers.isEmpty() ? QString() : markers.front().layerId.toString();
  const QString propertyPath = markers.isEmpty() ? QString() : markers.front().propertyPath;
  ClipboardManager::instance().copyKeyframeEasing(propertyPath, easing, layerId);
  timelineDebugMessage(
      QStringLiteral("Copied %1 %2 easing block%3 to clipboard")
          .arg(easing.size())
          .arg(easing.size() == 1 ? QStringLiteral("keyframe")
                                  : QStringLiteral("keyframes"))
          .arg(easing.size() == 1 ? QString() : QStringLiteral("s")));
}

void ArtifactTimelineWidget::pasteKeyframesAtPlayhead()
{
  if (!impl_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto* svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return;
  }

  ClipboardManager::instance().syncFromSystemClipboard();
  if (!ClipboardManager::instance().hasKeyframeData()) {
    return;
  }

  ArtifactLayerSelectionManager* selectionManager = nullptr;
  if (auto* app = ArtifactApplicationManager::instance()) {
    selectionManager = app->layerSelectionManager();
  }
  auto targetLayers = selectedTimelineLayers(selectionManager);
  if (targetLayers.isEmpty() && selectionManager && selectionManager->currentLayer()) {
    targetLayers.push_back(selectionManager->currentLayer());
  }
  if (targetLayers.isEmpty()) {
    return;
  }

  const qint64 frame = static_cast<qint64>(std::llround(std::max(0.0, impl_->currentFrame_)));
  const QJsonArray keyframes = ClipboardManager::instance().pasteKeyframes();
  const auto beforeSelectionKeys = impl_->painterTrackView_
                                       ? keyframeSelectionKeysFromMarkers(
                                             impl_->painterTrackView_->selectedKeyframeMarkers())
                                       : QSet<QString>{};
  const auto refs = collectPropertyRefsFromClipboardRecords(composition, targetLayers, keyframes);
  const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
  QSet<QString> selectionKeys;
  int mergedExistingKeyframeCount = 0;
  if (!pasteKeyframesToLayers(composition, targetLayers, keyframes, frame,
                              &selectionKeys, &mergedExistingKeyframeCount)) {
    return;
  }
  const auto afterSnapshots = captureKeyframePropertySnapshots(composition, refs);

  bool undoAccepted = true;
  if (auto* mgr = UndoManager::instance()) {
    QPointer<ArtifactTimelineWidget> self(this);
    const QSet<QString> afterSelectionKeys = selectionKeys;
    undoAccepted = mgr->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
        QStringLiteral("Paste Keyframes at Playhead"),
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, afterSnapshots, afterSelectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, afterSnapshots);
          if (!self) {
            return applied;
          }
          self->refreshTracks();
          if (self->impl_ && self->impl_->painterTrackView_) {
            self->impl_->painterTrackView_->setSelectedKeyframeKeys(afterSelectionKeys);
          }
          self->updateKeyframeState();
          self->updateSelectionState();
          return applied;
        }},
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, beforeSnapshots, beforeSelectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, beforeSnapshots);
          if (!self) {
            return applied;
          }
          self->refreshTracks();
          if (self->impl_ && self->impl_->painterTrackView_) {
            self->impl_->painterTrackView_->setSelectedKeyframeKeys(beforeSelectionKeys);
          }
          self->updateKeyframeState();
          self->updateSelectionState();
          return applied;
        }}));
    if (!undoAccepted) {
      applyKeyframePropertySnapshots(composition, beforeSnapshots);
      refreshTracks();
      if (impl_->painterTrackView_) {
        impl_->painterTrackView_->setSelectedKeyframeKeys(beforeSelectionKeys);
      }
      updateKeyframeState();
      updateSelectionState();
      return;
    }
  }
  if (auto* svc = ArtifactProjectService::instance()) {
    ArtifactCore::globalEventBus().publish<ProjectChangedEvent>(
        ProjectChangedEvent{QString(), QString()});
  }
  refreshTracks();
  if (impl_->painterTrackView_ && !selectionKeys.isEmpty()) {
    impl_->painterTrackView_->setSelectedKeyframeKeys(selectionKeys);
  }
  updateKeyframeState();
  const QString mergeNote = mergedExistingKeyframeCount > 0
                                ? (mergedExistingKeyframeCount == 1
                                       ? QStringLiteral(" (merged 1 existing keyframe at destination)")
                                       : QStringLiteral(" (merged %1 existing keyframes at destination)")
                                             .arg(mergedExistingKeyframeCount))
                                : QString();
  timelineDebugMessage(
      QStringLiteral("Pasted %1 %3 at F%2%4")
          .arg(keyframes.size())
          .arg(frame)
          .arg(keyframes.size() == 1 ? QStringLiteral("keyframe")
                                     : QStringLiteral("keyframes"))
          .arg(mergeNote));
}

bool ArtifactTimelineWidget::hasSelectedKeyframeArea() const
{
  if (!impl_ || !impl_->painterTrackView_) {
    return false;
  }
  const auto selectedMarkers = impl_->painterTrackView_->selectedKeyframeMarkers();
  return selectedMarkersFormFlatArea(impl_->painterTrackView_->keyframeMarkersView(),
                                     selectedMarkers);
}

QString ArtifactTimelineWidget::selectedKeyframeAreaSummary() const
{
  if (!impl_ || !impl_->painterTrackView_) {
    return {};
  }
  const auto selectedMarkers = impl_->painterTrackView_->selectedKeyframeMarkers();
  if (!selectedMarkersFormFlatArea(impl_->painterTrackView_->keyframeMarkersView(),
                                   selectedMarkers)) {
    return {};
  }
  return selectedAreaSummaryText(selectedMarkers);
}

bool ArtifactTimelineWidget::applyValueToSelectedKeyframeArea(
    const LayerID& layerId, const QString& propertyPath, const QVariant& value)
{
  if (!impl_ || !impl_->painterTrackView_ || layerId.isNil() ||
      propertyPath.trimmed().isEmpty()) {
    return false;
  }

  ArtifactCompositionPtr composition;
  if (auto* svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return false;
  }

  const auto selectedMarkers = impl_->painterTrackView_->selectedKeyframeMarkers();
  if (selectedMarkers.size() != 2) {
    return false;
  }
  for (const auto& marker : selectedMarkers) {
    if (marker.layerId != layerId || marker.propertyPath != propertyPath) {
      return false;
  }
}

  if (!selectedMarkersFormFlatArea(impl_->painterTrackView_->keyframeMarkersView(),
                                   selectedMarkers)) {
    return false;
  }

  const QVector<KeyframePropertyRef> refs{{layerId, propertyPath}};
  const auto beforeSnapshots = captureKeyframePropertySnapshots(composition, refs);
  if (beforeSnapshots.isEmpty()) {
    return false;
  }
  auto afterSnapshots = beforeSnapshots;
  const double fps = timelineFrameRateFallback(composition);
  const int64_t scale = static_cast<int64_t>(std::llround(fps));
  for (auto& snapshot : afterSnapshots) {
    if (snapshot.layerId != layerId || snapshot.propertyPath != propertyPath) {
      continue;
    }
    for (auto& keyframe : snapshot.keyframes) {
      const qint64 frame = keyframe.time.rescaledTo(scale);
      for (const auto& marker : selectedMarkers) {
        if (frame == static_cast<qint64>(std::llround(marker.frame))) {
          keyframe.value = value;
        }
      }
    }
  }

  const auto selectionKeys = keyframeSelectionKeysFromMarkers(selectedMarkers);
  if (!applyKeyframePropertySnapshots(composition, afterSnapshots)) {
    return false;
  }
  bool undoAccepted = true;
  if (auto* mgr = UndoManager::instance()) {
    QPointer<ArtifactTimelineWidget> self(this);
    undoAccepted = mgr->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
        QStringLiteral("Set Keyframe Area Value"),
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, afterSnapshots, selectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, afterSnapshots);
          if (!self) {
            return applied;
          }
          self->refreshTracks();
          if (self->impl_ && self->impl_->painterTrackView_) {
            self->impl_->painterTrackView_->setSelectedKeyframeKeys(selectionKeys);
          }
          self->updateKeyframeState();
          self->updateSelectionState();
          return applied;
        }},
        TimelineKeyframeSnapshotCommand::Operation{
        [self, composition, beforeSnapshots, selectionKeys]() {
          const bool applied =
              applyKeyframePropertySnapshots(composition, beforeSnapshots);
          if (!self) {
            return applied;
          }
          self->refreshTracks();
          if (self->impl_ && self->impl_->painterTrackView_) {
            self->impl_->painterTrackView_->setSelectedKeyframeKeys(selectionKeys);
          }
          self->updateKeyframeState();
          self->updateSelectionState();
          return applied;
        }}));
    if (!undoAccepted) {
      applyKeyframePropertySnapshots(composition, beforeSnapshots);
    }
  }
  if (!undoAccepted) {
    refreshTracks();
    if (impl_->painterTrackView_) {
      impl_->painterTrackView_->setSelectedKeyframeKeys(selectionKeys);
    }
    updateKeyframeState();
    updateSelectionState();
    return false;
  }

  refreshTracks();
  if (impl_->painterTrackView_) {
    impl_->painterTrackView_->setSelectedKeyframeKeys(selectionKeys);
  }
  updateKeyframeState();
  updateSelectionState();
  timelineDebugMessage(
      QStringLiteral("Applied area value to 2 keyframes for %1").arg(propertyPath));
  return true;
}

void ArtifactTimelineWidget::pasteKeyframeEasingToSelectedKeyframes()
{
  if (!impl_ || !impl_->painterTrackView_) {
    return;
  }

  ArtifactCompositionPtr composition;
  if (auto* svc = ArtifactProjectService::instance()) {
    composition = svc->currentComposition().lock();
  }
  if (!composition) {
    return;
  }

  ClipboardManager::instance().syncFromSystemClipboard();
  if (!ClipboardManager::instance().hasKeyframeEasingData()) {
    return;
  }

  const auto targets = impl_->painterTrackView_->selectedKeyframeMarkers();
  if (targets.isEmpty()) {
    return;
  }

  const QJsonArray easing = ClipboardManager::instance().pasteKeyframeEasing();
  const auto records = buildKeyframeEasingChangeRecords(composition, targets, easing);
  if (records.isEmpty()) {
    return;
  }

  const auto selectionKeys = keyframeSelectionKeysFromMarkers(targets);
  if (auto* mgr = UndoManager::instance()) {
    if (!mgr->push(std::make_unique<ApplyInterpolationCommand>(
            records, QStringLiteral("Paste Keyframe Easing")))) {
      return;
    }
  } else {
    applyInterpolationChangeRecords(records, true, false);
  }

  refreshTracks();
  if (impl_->painterTrackView_) {
    impl_->painterTrackView_->setSelectedKeyframeKeys(selectionKeys);
  }
  updateKeyframeState();
  updateSelectionState();
  timelineDebugMessage(
      QStringLiteral("Pasted easing to %1 selected %2")
          .arg(targets.size())
          .arg(targets.size() == 1 ? QStringLiteral("keyframe")
                                  : QStringLiteral("keyframes")));
}

}; // namespace Artifact
