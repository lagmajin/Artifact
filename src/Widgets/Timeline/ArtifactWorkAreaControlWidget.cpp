module;
#include <QColor>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QPaintEvent>
#include <QPen>
#include <QPointF>
#include <QRect>
#include <QRectF>
#include <QString>
#include <QWidget>
#include <QPainter>
#include <QMouseEvent>
#include "TimelinePlayheadDraw.hpp"

#include <wobjectimpl.h>
module Artifact.Widget.WorkAreaControlWidget;

import Core.ArtifactMath;
import Event.Bus;
import Artifact.Event.Timeline.View.Types;
import Widgets.Utils.CSS;

namespace Artifact
{
	W_OBJECT_IMPL(WorkAreaControl)

 namespace
 {
  struct TimelineTheme
  {
   QColor background;
   QColor surface;
   QColor border;
   QColor accent;
  };

  TimelineTheme timelineTheme()
  {
   const auto& theme = ArtifactCore::currentDCCTheme();
   return {
    QColor(theme.backgroundColor),
    QColor(theme.secondaryBackgroundColor),
    QColor(theme.borderColor),
    QColor(theme.accentColor),
   };
  }
 }
	
 class WorkAreaControl::Impl
 {
 public:
  enum class DragMode {
    None,
    LeftHandle,
    RightHandle,
    BodyMove,
    BodyScale,
  };

  DragMode dragMode{DragMode::None};
  bool draggingLeft{ false };
  bool draggingRight{ false };
  bool draggingRange{ false };
  float dragGrabRatio{ 0.0f };
  float dragStartCenter{ 0.5f };
  float dragStartLength{ 1.0f };
  float dragStartPointerNorm{ 0.0f };
  bool hoveringLeft{ false };
  bool hoveringRight{ false };
  bool hoveringRange{ false };
  double rulerPixelsPerFrame{ 0.0 };
  double rulerHorizontalOffset{ 0.0 };
  double frameRate{ 30.0 };
 };

 

 WorkAreaControl::WorkAreaControl(QWidget* parent /*= nullptr*/):QWidget(parent),impl_(new Impl())
 {
  setMouseTracking(true);
  setMinimumHeight(26);
  setToolTip(
      QStringLiteral("Work Area | B sets the start and N sets the end at the playhead. Drag the bar to move, Ctrl+drag to scale, or drag a handle to trim."));
  setAccessibleName(QStringLiteral("Work area"));
  setAccessibleDescription(
      QStringLiteral("Press B to set the work area start or N to set its end at the playhead. Drag the bar to move, Ctrl-drag to scale, or drag a handle to trim."));
}

 WorkAreaControl::~WorkAreaControl()
 {
  delete impl_;
 }

 void WorkAreaControl::workAreaChanged()
 {
  ArtifactCore::globalEventBus().publish<TimelineWorkAreaChangeRequestedEvent>(
      TimelineWorkAreaChangeRequestedEvent{start, end});
 }

 void WorkAreaControl::setStart(float s) {
  if (start != s) {
    start = s;
    setAccessibleDescription(QStringLiteral(
        "Work area from %1 to %2. Drag the bar to move it, Ctrl-drag to scale it, or drag its handles to trim it")
        .arg(QString::number(start * 100.0f, 'f', 1) + QStringLiteral("%"))
        .arg(QString::number(end * 100.0f, 'f', 1) + QStringLiteral("%")));
    update();
  }
 }

 void WorkAreaControl::setEnd(float e) {
  if (end != e) {
    end = e;
    setAccessibleDescription(QStringLiteral(
        "Work area from %1 to %2. Drag the bar to move it, Ctrl-drag to scale it, or drag its handles to trim it")
        .arg(QString::number(start * 100.0f, 'f', 1) + QStringLiteral("%"))
        .arg(QString::number(end * 100.0f, 'f', 1) + QStringLiteral("%")));
    update();
  }
 }

 void WorkAreaControl::setCurrentFrame(float frame) {
  const float maxFrame = ArtifactCore::artifactMax(0.0f, totalFrames - 1.0f);
  const float finiteFrame = ArtifactCore::artifactIsFinite(frame) ? frame : 0.0f;
  const float clamped = ArtifactCore::artifactClamp(finiteFrame, 0.0f, maxFrame);
  if (currentFrame != clamped) {
    currentFrame = clamped;
    update();
  }
 }

 void WorkAreaControl::setTotalFrames(float frames) {
  const float finiteFrames = ArtifactCore::artifactIsFinite(frames) ? frames : 1.0f;
  const float clamped = ArtifactCore::artifactMax(1.0f, finiteFrames);
  if (totalFrames != clamped) {
    totalFrames = clamped;
    currentFrame = ArtifactCore::artifactClamp(currentFrame, 0.0f, ArtifactCore::artifactMax(0.0f, totalFrames - 1.0f));
    update();
  }
 }

 void WorkAreaControl::setFrameRate(double fps) {
  const double sanitized =
      ArtifactCore::artifactIsFinite(fps) ? ArtifactCore::artifactMax(1.0, fps) : 1.0;
  if (ArtifactCore::artifactAbs(impl_->frameRate - sanitized) > 0.0001) {
    impl_->frameRate = sanitized;
    update();
  }
 }

 void WorkAreaControl::setRulerPixelsPerFrame(double ppf) {
  const double sanitized =
      ArtifactCore::artifactIsFinite(ppf) ? ArtifactCore::artifactMax(0.0, ppf) : 0.0;
  if (ArtifactCore::artifactAbs(impl_->rulerPixelsPerFrame - sanitized) > 0.0001) {
    impl_->rulerPixelsPerFrame = sanitized;
    update();
  }
 }

 void WorkAreaControl::setRulerHorizontalOffset(double offset) {
  const double sanitized =
      ArtifactCore::artifactIsFinite(offset) ? ArtifactCore::artifactMax(0.0, offset) : 0.0;
  if (ArtifactCore::artifactAbs(impl_->rulerHorizontalOffset - sanitized) > 0.0001) {
    impl_->rulerHorizontalOffset = sanitized;
    update();
  }
 }

 void WorkAreaControl::paintEvent(QPaintEvent*)
 {
  QPainter p(this);
  TimelinePlayheadDraw::enableTimelinePainterHints(p);
  const TimelineTheme theme = timelineTheme();

  // Background
  p.fillRect(rect(), theme.background);

  // Constrain usable width to keep handles fully inside
  const int handleHalfW = 6;
  const int handleW = handleHalfW * 2;
  int usableWidth = width() - handleW;

  int x1 = handleHalfW + static_cast<int>(start * usableWidth);
  int x2 = handleHalfW + static_cast<int>(end * usableWidth);

  // Darken outside range
  p.fillRect(0, 0, x1, height(), QColor(0, 0, 0, 100));
  p.fillRect(x2, 0, width() - x2, height(), QColor(0, 0, 0, 100));

  // Range strip
  QRect rangeRect(x1, 0, x2 - x1, height());
  // Keep the range subordinate to clips and keyframes. Warm ochre is reserved
  // for direct manipulation so the idle bar matches the approved slate mock.
  const bool rangeActive = impl_->draggingLeft || impl_->draggingRight ||
                           impl_->draggingRange || impl_->hoveringLeft ||
                           impl_->hoveringRight || impl_->hoveringRange;
  const QColor workAreaColor = rangeActive ? QColor(190, 143, 54)
                                           : QColor(55, 63, 71);
  p.fillRect(rangeRect, QColor(workAreaColor.red(), workAreaColor.green(),
                               workAreaColor.blue(), 232));

  // Bottom border for work area
  p.setPen(QPen(workAreaColor.lighter(rangeActive ? 118 : 115), 1));
  p.drawLine(x1, height() - 1, x2, height() - 1);

  const double durationFrames =
      ArtifactCore::artifactMax(0.0, static_cast<double>(end - start) *
                        static_cast<double>(ArtifactCore::artifactMax(1.0f, totalFrames)));
  const int durationSeconds =
      static_cast<int>(ArtifactCore::artifactLlround(durationFrames / impl_->frameRate));
  const int hours = durationSeconds / 3600;
  const int minutes = (durationSeconds / 60) % 60;
  const int seconds = durationSeconds % 60;
  const QString durationText =
      hours > 0
          ? QStringLiteral("%1:%2:%3")
                .arg(hours)
                .arg(minutes, 2, 10, QLatin1Char('0'))
                .arg(seconds, 2, 10, QLatin1Char('0'))
          : QStringLiteral("%1:%2")
                .arg(minutes)
                .arg(seconds, 2, 10, QLatin1Char('0'));
  if (rangeRect.width() > 28) {
    QFont labelFont = p.font();
    labelFont.setBold(true);
    labelFont.setPointSize(ArtifactCore::artifactMax(8, labelFont.pointSize() - 1));
    p.setFont(labelFont);
    const QFontMetrics fm(labelFont);
    const QRect labelRect = rangeRect.adjusted(8, 1, -8, -2);
    p.setPen(QColor(0, 0, 0, 150));
    p.drawText(labelRect.translated(0, 1), Qt::AlignCenter,
               fm.elidedText(durationText, Qt::ElideRight, labelRect.width()));
    p.setPen(rangeActive ? QColor(255, 242, 210, 235)
                         : QColor(232, 238, 243, 226));
    p.drawText(labelRect, Qt::AlignCenter,
               fm.elidedText(durationText, Qt::ElideRight, labelRect.width()));
  }

  // High-contrast range handles use the same two-line grip language as the
  // navigator, while retaining the work area's warm color role.
  const int handleTopInset = 1;
  const int handleHeight = ArtifactCore::artifactMax(1, height() - 2);
  const auto drawHandle = [&p, &theme, &workAreaColor](
                              const QRectF& handleRect, bool highlighted) {
   p.setBrush(highlighted ? QColor(210, 165, 76)
                          : workAreaColor.lighter(126));
   p.setPen(QPen(theme.border.darker(145), 1));
   p.drawRoundedRect(handleRect, 2, 2);
   p.setPen(QPen(highlighted ? QColor(70, 52, 24)
                             : QColor(45, 54, 61), 2));
   const qreal centerX = handleRect.center().x();
   const qreal gripTop = handleRect.top() + 6.0;
   const qreal gripBottom = handleRect.bottom() - 6.0;
   p.drawLine(QPointF(centerX - 2.0, gripTop),
              QPointF(centerX - 2.0, gripBottom));
   p.drawLine(QPointF(centerX + 2.0, gripTop),
              QPointF(centerX + 2.0, gripBottom));
  };
  
  // Left handle
  drawHandle(QRectF(x1 - handleHalfW, handleTopInset, handleW, handleHeight),
             impl_->hoveringLeft || impl_->draggingLeft);
  
  // Right handle
  drawHandle(QRectF(x2 - handleHalfW, handleTopInset, handleW, handleHeight),
             impl_->hoveringRight || impl_->draggingRight);

  const float safeLastFrame = ArtifactCore::artifactMax(1.0f, totalFrames - 1.0f);
  const float clampedFrame = ArtifactCore::artifactClamp(currentFrame, 0.0f, safeLastFrame);
  // The playhead is viewport chrome, not a work-range handle. Keep it on the
  // same zoomed/scrolled ruler mapping as the scrub bar and track surface.
  // Only use full-duration normalization before the ruler mapping is ready.
  double playheadX = 0.0;
  if (impl_->rulerPixelsPerFrame > 0.001) {
    playheadX = static_cast<double>(clampedFrame) *
                    impl_->rulerPixelsPerFrame -
                impl_->rulerHorizontalOffset;
  } else {
    const float playheadNorm =
        ArtifactCore::artifactClamp(clampedFrame / safeLastFrame, 0.0f, 1.0f);
    playheadX = static_cast<double>(handleHalfW) +
                static_cast<double>(playheadNorm) * usableWidth;
  }
  playheadX = ArtifactCore::artifactClamp(playheadX, 0.0, static_cast<double>(ArtifactCore::artifactMax(0, width() - 1)));
  const auto drawPlayheadProperty = property("timelineDrawPlayhead");
  if (!drawPlayheadProperty.isValid() || drawPlayheadProperty.toBool()) {
    TimelinePlayheadDraw::drawPlayhead(
        p, static_cast<qreal>(playheadX), 0.0,
        static_cast<qreal>(height()) - 1.0, false);
  }
}

 void WorkAreaControl::mouseMoveEvent(QMouseEvent* ev)
 {
  const bool ctrlDown = (ev->modifiers() & Qt::ControlModifier) != 0;
  const int handleHalfW = 6;
  const int handleW = handleHalfW * 2;
  const int usableWidth = ArtifactCore::artifactMax(1, width() - handleW);

  // Update hover state
  int x1 = handleHalfW + static_cast<int>(start * usableWidth);
  int x2 = handleHalfW + static_cast<int>(end * usableWidth);
  
  bool newHoverLeft = QRect(x1 - handleHalfW, 0, handleW, height()).contains(ev->pos());
  bool newHoverRight = QRect(x2 - handleHalfW, 0, handleW, height()).contains(ev->pos());
  bool newHoverRange = QRect(x1 + handleHalfW, 0, ArtifactCore::artifactMax(0, x2 - x1 - handleW), height()).contains(ev->pos());
  
  bool hoverChanged = (impl_->hoveringLeft != newHoverLeft) || 
                      (impl_->hoveringRight != newHoverRight) || 
                      (impl_->hoveringRange != newHoverRange);
  
  impl_->hoveringLeft = newHoverLeft;
  impl_->hoveringRight = newHoverRight;
  impl_->hoveringRange = newHoverRange;
  
  // Update cursor
  if (impl_->hoveringLeft || impl_->hoveringRight) {
    setCursor(Qt::SizeHorCursor);
  } else if (impl_->hoveringRange) {
    setCursor(ctrlDown ? Qt::SizeHorCursor : Qt::SizeAllCursor);
  } else {
    unsetCursor();
  }
  
  if (hoverChanged) {
    update();
  }

  if (!(ev->buttons() & Qt::LeftButton)) {
   impl_->draggingLeft = impl_->draggingRight = impl_->draggingRange = false;
   return;
  }

  const float oldStart = start;
  const float oldEnd = end;

  if (impl_->dragMode == Impl::DragMode::LeftHandle || impl_->draggingLeft) {
   float newStart = (float(ev->pos().x()) - handleHalfW) / float(usableWidth);
   setStart(qBound(0.0f, newStart, end - 0.01f));
  }
  else if (impl_->dragMode == Impl::DragMode::RightHandle || impl_->draggingRight) {
   float newEnd = (float(ev->pos().x()) - handleHalfW) / float(usableWidth);
   setEnd(qBound(start + 0.01f, newEnd, 1.0f));
  } else if (impl_->dragMode == Impl::DragMode::BodyScale) {
   const float pointerNorm = (float(ev->pos().x()) - handleHalfW) / float(usableWidth);
   const float delta = pointerNorm - impl_->dragStartPointerNorm;
   const float newLength = ArtifactCore::artifactClamp(impl_->dragStartLength * (1.0f + delta), 0.01f, 1.0f);
   const float center = impl_->dragStartCenter;
   float newStart = center - newLength * 0.5f;
   float newEnd = center + newLength * 0.5f;
   if (newStart < 0.0f) {
    newEnd = ArtifactCore::artifactMin(1.0f, newEnd - newStart);
    newStart = 0.0f;
   }
   if (newEnd > 1.0f) {
    const float overflow = newEnd - 1.0f;
    newStart = ArtifactCore::artifactMax(0.0f, newStart - overflow);
    newEnd = 1.0f;
   }
   if (newEnd - newStart >= 0.01f) {
    setStart(newStart);
    setEnd(newEnd);
   }
  } else if (impl_->dragMode == Impl::DragMode::BodyMove || impl_->draggingRange) {
   const float range = ArtifactCore::artifactMax(0.01f, end - start);
   float left = (float(ev->pos().x()) - handleHalfW) / float(usableWidth) - impl_->dragGrabRatio;
   left = qBound(0.0f, left, 1.0f - range);
   setStart(left);
   setEnd(left + range);
  }
  if (start != oldStart || end != oldEnd) {
   workAreaChanged();
  }
 }

 void WorkAreaControl::mouseReleaseEvent(QMouseEvent*)
 {
  impl_->dragMode = Impl::DragMode::None;
  impl_->draggingLeft = impl_->draggingRight = impl_->draggingRange = false;
  // Reset hover state on release
  impl_->hoveringLeft = impl_->hoveringRight = impl_->hoveringRange = false;
  unsetCursor();
  update();
 }

 void WorkAreaControl::mousePressEvent(QMouseEvent* ev)
 {
  if (ev->button() != Qt::LeftButton) return;
  const bool ctrlDown = (ev->modifiers() & Qt::ControlModifier) != 0;
  const int handleHalfW = 6;
  const int handleW = handleHalfW * 2;
  const int usableWidth = ArtifactCore::artifactMax(1, width() - handleW);

  int x1 = handleHalfW + static_cast<int>(start * usableWidth);
  int x2 = handleHalfW + static_cast<int>(end * usableWidth);

  if (QRect(x1 - handleHalfW, 0, handleW, height()).contains(ev->pos())) {
   impl_->draggingLeft = true;
   impl_->dragMode = Impl::DragMode::LeftHandle;
  }
  else if (QRect(x2 - handleHalfW, 0, handleW, height()).contains(ev->pos())) {
   impl_->draggingRight = true;
   impl_->dragMode = Impl::DragMode::RightHandle;
  }
  else if (QRect(x1 + handleHalfW, 0, ArtifactCore::artifactMax(0, x2 - x1 - handleW), height()).contains(ev->pos())) {
   impl_->draggingRange = true;
   const float normalizedX = (float(ev->pos().x()) - handleHalfW) / float(usableWidth);
   impl_->dragGrabRatio = normalizedX - start;
   impl_->dragStartCenter = (start + end) * 0.5f;
   impl_->dragStartLength = ArtifactCore::artifactMax(0.01f, end - start);
   impl_->dragStartPointerNorm = normalizedX;
   impl_->dragMode = ctrlDown ? Impl::DragMode::BodyScale : Impl::DragMode::BodyMove;
  }
 }

 void WorkAreaControl::leaveEvent(QEvent* event)
 {
  impl_->hoveringLeft = impl_->hoveringRight = impl_->hoveringRange = false;
  unsetCursor();
  update();
  QWidget::leaveEvent(event);
 }

};
