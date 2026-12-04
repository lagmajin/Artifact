module;
#include <utility>
#include <QDebug>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPolygon>
#include <QRect>
#include <QSizePolicy>
#include <QWidget>
#include <wobjectimpl.h>
#include "TimelinePlayheadDraw.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

module Artifact.Timeline.ScrubBar;

import ArtifactCore.Utils.PerformanceProfiler;
import Event.Bus;
import Artifact.Event.Timeline.Playback.Types;

import Frame.Position;
import Widgets.Utils.CSS;

namespace Artifact
{
 W_OBJECT_IMPL(ArtifactTimelineScrubBar)

 namespace
 {
  constexpr int kScrubBarHorizontalPadding = 8;

  struct TimelineTheme
  {
   QColor background;
   QColor surface;
   QColor border;
   QColor accent;
   QColor text;
  };

  TimelineTheme timelineTheme()
  {
   const auto& theme = ArtifactCore::currentDCCTheme();
   return {
    QColor(theme.backgroundColor),
    QColor(theme.secondaryBackgroundColor),
    QColor(theme.borderColor),
    QColor(theme.accentColor),
    QColor(theme.textColor),
   };
  }
 }

 class ArtifactTimelineScrubBar::Impl
 {
 public:
 Impl();
  ~Impl();

  FramePosition currentFrame_;
  double visualFrame_ = -1.0;
  int totalFrames_ = 100;
  bool dragging_ = false;
  int handleWidth_ = 10;
  int handleHeight_ = 22;
  bool seekLockDuringPlayback_ = true;
  bool isPlaying_ = false;
  bool hover_ = false;
  bool interactiveSeekingEnabled_ = true;
  bool cacheRangeVisible_ = false;
  int cacheRangeStart_ = 0;
  int cacheRangeEnd_ = 0;
   std::vector<bool> cacheBitmap_;
   std::vector<bool> failedBitmap_;
   std::vector<bool> onDiskBitmap_;
   // Paint fast path: bitmap emptiness cached in setters so paintEvent never
   // scans full-frame bitmaps per tick. Mutated only in the setters below.
   bool hasCacheBitmap_ = false;
   bool hasFailedBitmap_ = false;
   bool hasOnDiskBitmap_ = false;
  int fps_ = 30;
  double rulerPixelsPerFrame_ = 0.0;  // 0 = ruler無効
  double rulerHorizontalOffset_ = 0.0;

  int trackLeft(int width) const
  {
   if (width <= 1) return 0;
   return std::min(kScrubBarHorizontalPadding, width - 1);
  }

  int trackRight(int width) const
  {
   if (width <= 1) return 0;
   return std::max(trackLeft(width), width - trackLeft(width) - 1);
  }

  int frameToX(int frame, int width) const
  {
   const int left = trackLeft(width);
   const int right = trackRight(width);
   const int span = std::max(0, right - left);
   if (totalFrames_ <= 1 || span == 0) return left;
   const double ratio = static_cast<double>(frame) / (totalFrames_ - 1);
   return left + static_cast<int>(std::lround(ratio * span));
  }

  int xToFrame(int x, int width) const
  {
   const int left = trackLeft(width);
   const int right = trackRight(width);
   const int span = std::max(0, right - left);
   if (totalFrames_ <= 1 || span == 0) return 0;
   const int clampedX = std::clamp(x, left, right);
   const double ratio = static_cast<double>(clampedX - left) / span;
   return static_cast<int>(std::lround(ratio * (totalFrames_ - 1)));
  }

  // When the ruler overlay is active, use zoom-based coordinates so that
  // the handle position and mouse-seek both align with the ruler tick marks.
  int resolveFrameToX(double frame, int width) const
  {
   if (rulerPixelsPerFrame_ > 0.001) {
    return static_cast<int>(std::round(frame * rulerPixelsPerFrame_ - rulerHorizontalOffset_));
   }
   return frameToX(static_cast<int>(std::lround(frame)), width);
  }

  int resolveXToFrame(int x, int width) const
  {
   if (rulerPixelsPerFrame_ > 0.001) {
    const double f = (static_cast<double>(x) + rulerHorizontalOffset_)
                     / std::max(0.001, rulerPixelsPerFrame_);
    return std::clamp(static_cast<int>(std::round(f)), 0, std::max(0, totalFrames_ - 1));
   }
   return xToFrame(x, width);
  }
 };

 ArtifactTimelineScrubBar::Impl::Impl()
  : currentFrame_(-1)
 {
 }

 ArtifactTimelineScrubBar::Impl::~Impl()
 {
 }

 ArtifactTimelineScrubBar::ArtifactTimelineScrubBar(QWidget* parent)
  : QWidget(parent), impl_(new Impl)
 {
  setAccessibleName(QStringLiteral("Timeline scrub bar"));
  setAccessibleDescription(QStringLiteral(
      "Scrub the timeline and review cached, failed, or on-disk frame ranges."));
  setFocusPolicy(Qt::StrongFocus);
  setAttribute(Qt::WA_NoSystemBackground, false);
  setAttribute(Qt::WA_OpaquePaintEvent, false);
  setAttribute(Qt::WA_StyledBackground, true);
  setMouseTracking(true);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setMinimumHeight(34);
 }

 ArtifactTimelineScrubBar::~ArtifactTimelineScrubBar()
 {
  delete impl_;
 }

 void ArtifactTimelineScrubBar::frameChanged(const FramePosition& frame)
 {
  ArtifactCore::globalEventBus().publish<TimelineSeekRequestedEvent>(
      TimelineSeekRequestedEvent{static_cast<double>(frame.framePosition())});
 }

 void ArtifactTimelineScrubBar::frameDragStarted()
 {
  ArtifactCore::globalEventBus().publish<TimelineScrubStartedEvent>(
      TimelineScrubStartedEvent{});
 }

 void ArtifactTimelineScrubBar::frameDragFinished()
 {
  ArtifactCore::globalEventBus().publish<TimelineScrubFinishedEvent>(
      TimelineScrubFinishedEvent{});
 }

 QSize ArtifactTimelineScrubBar::sizeHint() const
 {
  return QSize(640, 20);
 }

 QSize ArtifactTimelineScrubBar::minimumSizeHint() const
 {
  return QSize(120, 20);
 }

 FramePosition ArtifactTimelineScrubBar::currentFrame() const
 {
  return impl_->currentFrame_;
 }

void ArtifactTimelineScrubBar::setCurrentFrame(const FramePosition& frame)
{
  const int frameValue = impl_->totalFrames_ > 0
      ? qBound(0, frame.framePosition(), impl_->totalFrames_ - 1)
      : 0;
  const bool isFrameChanged = impl_->currentFrame_.framePosition() != frameValue;

  if (isFrameChanged) {
   impl_->currentFrame_ = FramePosition(frameValue);
  }
  impl_->visualFrame_ = static_cast<double>(frameValue);
  update();
 }

 void ArtifactTimelineScrubBar::setVisualFrame(double frame)
 {
  const double maxFrame =
      std::max(0.0, static_cast<double>(impl_->totalFrames_ - 1));
  const double finiteFrame = std::isfinite(frame) ? frame : 0.0;
  const double clamped = std::clamp(finiteFrame, 0.0, maxFrame);
  if (std::abs(impl_->visualFrame_ - clamped) > 0.0001) {
   impl_->visualFrame_ = clamped;
   update();
  }
 }

 void ArtifactTimelineScrubBar::setTotalFrames(int totalFrames)
 {
  const int normalizedTotalFrames = std::max(0, totalFrames);
  if (impl_->totalFrames_ == normalizedTotalFrames) {
   return;
  }
  impl_->totalFrames_ = normalizedTotalFrames;
  if (normalizedTotalFrames == 0) {
   impl_->cacheRangeStart_ = 0;
   impl_->cacheRangeEnd_ = 0;
   impl_->currentFrame_ = FramePosition(0);
   impl_->visualFrame_ = 0.0;
  } else {
   impl_->cacheRangeStart_ = std::clamp(impl_->cacheRangeStart_, 0,
                                        normalizedTotalFrames - 1);
   impl_->cacheRangeEnd_ = std::clamp(impl_->cacheRangeEnd_, 0,
                                      normalizedTotalFrames - 1);
   if (impl_->currentFrame_.framePosition() >= normalizedTotalFrames) {
    setCurrentFrame(FramePosition(normalizedTotalFrames - 1));
   }
  }
  update();
 }

 int ArtifactTimelineScrubBar::totalFrames() const
 {
  return impl_->totalFrames_;
 }

 void ArtifactTimelineScrubBar::setSeekLockDuringPlayback(bool lock)
 {
  impl_->seekLockDuringPlayback_ = lock;
 }

 bool ArtifactTimelineScrubBar::isSeekLockedDuringPlayback() const
 {
  return impl_->seekLockDuringPlayback_;
 }

 void ArtifactTimelineScrubBar::setIsPlaying(bool playing)
 {
  impl_->isPlaying_ = playing;
 }

  bool ArtifactTimelineScrubBar::isPlaying() const
  {
   return impl_->isPlaying_;
  }

  void ArtifactTimelineScrubBar::setFps(int fps)
  {
   if (fps > 0 && impl_->fps_ != fps) {
    impl_->fps_ = fps;
    update();
   }
  }

  int ArtifactTimelineScrubBar::fps() const
  {
   return impl_->fps_;
  }

 void ArtifactTimelineScrubBar::setCachedFrameRange(int startFrame, int endFrame, bool visible)
 {
  const int maxFrame = std::max(0, impl_->totalFrames_ - 1);
  const int clampedStart = std::clamp(std::min(startFrame, endFrame), 0, maxFrame);
  const int clampedEnd = std::clamp(std::max(startFrame, endFrame), 0, maxFrame);
  const bool changed = impl_->cacheRangeVisible_ != visible ||
                       impl_->cacheRangeStart_ != clampedStart ||
                       impl_->cacheRangeEnd_ != clampedEnd;
  impl_->cacheRangeVisible_ = visible;
  impl_->cacheRangeStart_ = clampedStart;
  impl_->cacheRangeEnd_ = clampedEnd;
  setAccessibleDescription(visible
      ? QStringLiteral("Scrub the timeline and review the cached frame range.")
      : QStringLiteral("Scrub the timeline. No RAM preview cache range is available."));
  if (changed) {
   update();
  }
 }

 void ArtifactTimelineScrubBar::setCacheBitmap(const std::vector<bool>& bitmap)
 {
   if (impl_->cacheBitmap_ != bitmap) {
    impl_->cacheBitmap_ = bitmap;
    const bool hasCache = std::any_of(bitmap.begin(), bitmap.end(),
                                      [](const bool cached) { return cached; });
    impl_->hasCacheBitmap_ = hasCache;
   setAccessibleDescription(hasCache
       ? QStringLiteral("Scrub the timeline and review cached frame ranges.")
       : QStringLiteral("Scrub the timeline. No cached frames are available."));
   update();
  }
 }

 void ArtifactTimelineScrubBar::setFrameStateBitmaps(
     const std::vector<bool>& readyBitmap,
     const std::vector<bool>& failedBitmap,
     const std::vector<bool>& onDiskBitmap)
 {
  const bool changed = impl_->cacheBitmap_ != readyBitmap ||
                       impl_->failedBitmap_ != failedBitmap ||
                       impl_->onDiskBitmap_ != onDiskBitmap;
  if (!changed) {
   return;
  }
   impl_->cacheBitmap_ = readyBitmap;
   impl_->failedBitmap_ = failedBitmap;
   impl_->onDiskBitmap_ = onDiskBitmap;
   impl_->hasCacheBitmap_ = std::any_of(readyBitmap.begin(), readyBitmap.end(),
                                        [](const bool cached) { return cached; });
   impl_->hasOnDiskBitmap_ = std::any_of(onDiskBitmap.begin(), onDiskBitmap.end(),
                                         [](const bool cached) { return cached; });
   impl_->hasFailedBitmap_ = std::any_of(failedBitmap.begin(), failedBitmap.end(),
                                         [](const bool failed) { return failed; });
   const bool hasCache = impl_->hasCacheBitmap_ || impl_->hasOnDiskBitmap_;
   const bool hasFailures = impl_->hasFailedBitmap_;
  setAccessibleDescription(
      hasCache ? QStringLiteral("Scrub the timeline and review cached frame ranges.")
               : hasFailures
                   ? QStringLiteral("Scrub the timeline. Cached frame generation has failures.")
                   : QStringLiteral("Scrub the timeline. No cache information is available."));
  update();
 }

 void ArtifactTimelineScrubBar::setInteractiveSeekingEnabled(bool enabled)
 {
  if (impl_->interactiveSeekingEnabled_ == enabled) {
   return;
  }
  impl_->interactiveSeekingEnabled_ = enabled;
  if (!enabled) {
   impl_->dragging_ = false;
   impl_->hover_ = false;
   setCursor(Qt::ArrowCursor);
  }
  update();
 }

 bool ArtifactTimelineScrubBar::interactiveSeekingEnabled() const
 {
  return impl_->interactiveSeekingEnabled_;
 }

 void ArtifactTimelineScrubBar::keyPressEvent(QKeyEvent* event)
 {
  if (impl_->totalFrames_ <= 0 ||
      (impl_->isPlaying_ && impl_->seekLockDuringPlayback_)) {
   event->ignore();
   return;
  }

  int step = 0;
  switch (event->key()) {
  case Qt::Key_Left:
   step = -1;
   break;
  case Qt::Key_Right:
   step = 1;
   break;
  case Qt::Key_PageUp:
   step = -std::max(1, impl_->fps_);
   break;
  case Qt::Key_PageDown:
   step = std::max(1, impl_->fps_);
   break;
  case Qt::Key_Home:
   step = -impl_->currentFrame_.framePosition();
   break;
  case Qt::Key_End:
   step = impl_->totalFrames_ - 1 - impl_->currentFrame_.framePosition();
   break;
  default:
   event->ignore();
   return;
  }

  const int nextFrame = qBound(0, impl_->currentFrame_.framePosition() + step,
                               impl_->totalFrames_ - 1);
  if (nextFrame != impl_->currentFrame_.framePosition()) {
   impl_->currentFrame_ = FramePosition(nextFrame);
   impl_->visualFrame_ = static_cast<double>(nextFrame);
   update();
   frameChanged(impl_->currentFrame_);
  }
  event->accept();
 }

 void ArtifactTimelineScrubBar::setRulerPixelsPerFrame(double ppf)
 {
  const double sanitized = std::isfinite(ppf) ? std::max(0.0, ppf) : 0.0;
  if (std::abs(impl_->rulerPixelsPerFrame_ - sanitized) > 0.0001) {
   impl_->rulerPixelsPerFrame_ = sanitized;
   update();
  }
 }

 void ArtifactTimelineScrubBar::setRulerHorizontalOffset(double offset)
 {
  const double sanitized = std::isfinite(offset) ? std::max(0.0, offset) : 0.0;
  if (std::abs(impl_->rulerHorizontalOffset_ - sanitized) > 0.0001) {
   impl_->rulerHorizontalOffset_ = sanitized;
   update();
  }
 }

 int ArtifactTimelineScrubBar::rulerFrameToX(double frame) const
 {
  if (!impl_) {
   return 0;
  }
  return static_cast<int>(std::lround(impl_->resolveFrameToX(std::max(0.0, frame), width())));
 }

 void ArtifactTimelineScrubBar::paintEvent(QPaintEvent* event)
 {
  ArtifactCore::ProfileTimer _profTimer("ScrubBarPaint",
                                        ArtifactCore::ProfileCategory::UI);
  Q_UNUSED(event);
  QPainter p(this);
  TimelinePlayheadDraw::enableTimelinePainterHints(p);
  const TimelineTheme theme = timelineTheme();

  const QRect r = rect();
  const int w = r.width();
  const int h = r.height();
  const double visualFrame =
      impl_->visualFrame_ >= 0.0
          ? impl_->visualFrame_
          : static_cast<double>(impl_->currentFrame_.framePosition());
  const int currentX = impl_->resolveFrameToX(std::max(0.0, visualFrame), w);
  const int railHalfH = std::max(2, h / 10);
  const int railBottomInset = std::max(3, h / 10);
  const int centerY = h - railBottomInset - railHalfH;
  const int trackLeft = impl_->trackLeft(w);
  const int trackRight = impl_->trackRight(w);
  const int topBandHeight = std::max(24, h * 3 / 5);
  const QRect railRect(trackLeft, centerY - railHalfH + 2, std::max(1, trackRight - trackLeft + 1), railHalfH * 2);

  const QColor bgTop(35, 39, 43);
  const QColor bgBottom(35, 39, 43);
  const QColor railColor = theme.surface.darker(124);
  const QColor railBorder = theme.border;
  const QColor cacheBaseColor(75, 190, 112);
  
  QLinearGradient bgGrad(r.topLeft(), r.bottomLeft());
  bgGrad.setColorAt(0.0, bgTop);
  bgGrad.setColorAt(1.0, bgBottom);
  p.fillRect(r, bgGrad);

  QRect topBand = r;
  topBand.setHeight(topBandHeight);
  QLinearGradient topBandGrad(topBand.topLeft(), topBand.bottomLeft());
  topBandGrad.setColorAt(0.0, bgTop);
  topBandGrad.setColorAt(1.0, bgBottom);
  p.fillRect(topBand, topBandGrad);

  p.setPen(theme.background.darker(160));
  p.drawLine(r.topLeft(), r.topRight());
  p.setPen(theme.background.darker(210));
  p.drawLine(r.bottomLeft(), r.bottomRight());
  p.setPen(theme.border.darker(115));
  p.drawRect(r.adjusted(0, 0, -1, -1));

  // ── ルーラー描画 ──────────────────────
  if (impl_->rulerPixelsPerFrame_ > 0.001) {
   const double ppf    = impl_->rulerPixelsPerFrame_;
   const double xOff   = impl_->rulerHorizontalOffset_;
   constexpr int kMajorStepCandidates[] = {1,2,5,10,15,20,30,50,100,150,200,300,600};
   int majorStep = 10;
   for (int c : kMajorStepCandidates) {
    if (c * ppf >= 100.0) { majorStep = c; break; }
   }
   const int fps = std::max(1, impl_->fps_);
   if (fps * ppf >= 100.0 && ppf < 30.0) majorStep = fps;
   else if (majorStep >= fps) majorStep = ((majorStep + fps - 1) / fps) * fps;
   const int minorStep = majorStep % 5 == 0 ? majorStep / 5
       : majorStep % 2 == 0 ? majorStep / 2 : 1;

   const int fStart = std::max(0, static_cast<int>(std::floor(xOff / ppf)));
   const int fEnd   = std::min(impl_->totalFrames_,
                               static_cast<int>(std::ceil((xOff + w) / ppf)) + 1);

   QFont rulerFont;
   rulerFont.setPixelSize(12);
   p.setFont(rulerFont);
   const QFontMetrics rulerMetrics(p.font());

   double lastLabelRight = -1.0;
   for (int f = (fStart / minorStep) * minorStep; f <= fEnd; f += minorStep) {
    const double rx = f * ppf - xOff;
    if (rx < 0.0 || rx > w) continue;
    const bool isMajor = (f % majorStep) == 0;
    const int tickH = isMajor ? (topBandHeight - 2) : (topBandHeight / 2);
     p.setPen(QPen(isMajor ? theme.border.lighter(138) : theme.border.darker(124), 1));
    p.drawLine(QPointF(rx, topBandHeight - tickH), QPointF(rx, topBandHeight - 1));
    if (isMajor) {
     const int seconds = f / fps;
     QString label = QStringLiteral("%1:%2")
         .arg(seconds / 60, 2, 10, QLatin1Char('0'))
         .arg(seconds % 60, 2, 10, QLatin1Char('0'));
     if (majorStep < fps)
       label += QStringLiteral(":%1").arg(f % fps, 2, 10, QLatin1Char('0'));
     const double labelW = static_cast<double>(rulerMetrics.horizontalAdvance(label));
     const double labelX = rx + 3.0;
     if (labelX <= lastLabelRight + 6.0) continue;
     p.setPen(QColor(190, 198, 205));
     p.drawText(QRectF(labelX, 0.0, labelW + 6.0, topBandHeight - 2), Qt::AlignLeft | Qt::AlignVCenter, label);
     lastLabelRight = labelX + labelW;
    }
   }
  }

  // ── レール描画 ──────────────────────
  p.setPen(QPen(railBorder.darker(116), 1));
  p.setBrush(railColor);
  p.drawRoundedRect(railRect, railHalfH, railHalfH);

  // ── キャッシュ描画 (Bitmap or Range) ──────────────────────
  if (impl_->cacheRangeVisible_) {
   const int cacheStartX = impl_->resolveFrameToX(impl_->cacheRangeStart_, w);
   const int cacheEndX = impl_->resolveFrameToX(impl_->cacheRangeEnd_, w);
   const int cacheLeft = std::clamp(std::min(cacheStartX, cacheEndX), railRect.left(), railRect.right());
   const int cacheRight = std::clamp(std::max(cacheStartX, cacheEndX), railRect.left(), railRect.right());
   const QRect cacheRect(cacheLeft, railRect.top(), std::max(1, cacheRight - cacheLeft + 1), railRect.height());
   if (cacheRect.width() > 1) {
    QColor requestedColor(218, 166, 76);
    requestedColor.setAlpha(42);
    p.setPen(Qt::NoPen);
    p.setBrush(requestedColor);
    p.drawRoundedRect(cacheRect.adjusted(0, 1, -1, -1), railHalfH, railHalfH);
   }
  }

   const auto drawFrameRuns = [&](const std::vector<bool>& bitmap,
                                  QColor color,
                                  const int topInset,
                                  const int bottomInset) {
    // Emptiness is pre-checked by callers via the cached has*Bitmap_ flags.
    const int frameLimit = std::min(static_cast<int>(bitmap.size()),
                                    std::max(0, impl_->totalFrames_));

   p.setPen(Qt::NoPen);
   p.setBrush(color);

   int startF = -1;
   for (int f = 0; f < frameLimit; ++f) {
    if (bitmap[f]) {
     if (startF == -1) {
      startF = f;
     }
    } else if (startF != -1) {
     const int x1 = impl_->resolveFrameToX(startF, w);
     const int x2 = impl_->resolveFrameToX(f, w);
     p.drawRect(QRect(x1, railRect.top() + topInset,
                      std::max(1, x2 - x1),
                      std::max(1, railRect.height() - topInset - bottomInset)));
     startF = -1;
    }
   }
   if (startF != -1) {
    const int x1 = impl_->resolveFrameToX(startF, w);
    const int x2 = impl_->resolveFrameToX(frameLimit, w);
    p.drawRect(QRect(x1, railRect.top() + topInset,
                     std::max(1, x2 - x1),
                     std::max(1, railRect.height() - topInset - bottomInset)));
   }
  };

   if (impl_->hasOnDiskBitmap_) {
    QColor onDiskColor(88, 148, 255);
    onDiskColor.setAlpha(118);
    drawFrameRuns(impl_->onDiskBitmap_, onDiskColor, 1, 1);
   }

   if (impl_->hasCacheBitmap_) {
    QColor cachedColor = cacheBaseColor.lighter(112);
    cachedColor.setAlpha(184);
    drawFrameRuns(impl_->cacheBitmap_, cachedColor, 2, 2);
   }

   if (impl_->hasFailedBitmap_) {
    QColor failedColor(232, 92, 92);
    failedColor.setAlpha(200);
    drawFrameRuns(impl_->failedBitmap_, failedColor, 4, 4);
   }

  // ── 再生ヘッド描画 ──────────────────────
  const int clampedX = std::clamp(currentX, railRect.left(), railRect.right());
  const auto drawPlayheadProperty = property("timelineDrawPlayhead");
  if (railRect.width() > 0 &&
      (!drawPlayheadProperty.isValid() || drawPlayheadProperty.toBool())) {
   TimelinePlayheadDraw::drawPlayhead(
       p, static_cast<qreal>(clampedX), 0.0, static_cast<qreal>(h) - 1.0, false);
  }

  // ── 目盛り描画 ──────────────────────
  if (impl_->totalFrames_ > 1 && railRect.width() > 20) {
   const int approxMajorCount = std::clamp(railRect.width() / 90, 6, 16);
   const int majorStepFrames = std::max(1, (impl_->totalFrames_ - 1) / approxMajorCount);
   const int minorStepFrames = std::max(1, majorStepFrames / 5);
   p.setPen(QPen(theme.border.darker(110), 1));
   for (int f = 0; f < impl_->totalFrames_; f += minorStepFrames) {
    const int x = impl_->frameToX(f, w);
    if (x < railRect.left() || x > railRect.right()) continue;
    const bool major = (f % majorStepFrames) == 0;
    const int tickH = major ? 6 : 3;
    p.drawLine(x, railRect.top() - tickH, x, railRect.top() - 1);
   }
  }

  // ── ラベル描画 ──────────────────────
  const int frame = impl_->currentFrame_.framePosition();
  const int fps = impl_->fps_ > 0 ? impl_->fps_ : 30;
  const int totalSeconds = frame / fps;
  const int ff = frame % fps;
  const int ss = totalSeconds % 60;
  const int mm = (totalSeconds / 60) % 60;
  const int hh = totalSeconds / 3600;
   const bool hasReadyCache = impl_->hasCacheBitmap_;
   const bool hasOnDiskCache = impl_->hasOnDiskBitmap_;
   const bool hasFailedCache = impl_->hasFailedBitmap_;
  const QString leftLabel = impl_->cacheRangeVisible_ || hasReadyCache || hasOnDiskCache
      ? QStringLiteral("RAM Cache")
      : hasFailedCache
          ? QStringLiteral("RAM Cache: errors")
          : QStringLiteral("RAM Cache: unavailable");
  const QString rightLabel = QString("%1:%2:%3:%4")
   .arg(hh, 2, 10, QChar('0')).arg(mm, 2, 10, QChar('0'))
   .arg(ss, 2, 10, QChar('0')).arg(ff, 2, 10, QChar('0'));

  p.setPen(theme.text.darker(112));
  p.drawText(QRect(10, 0, 88, h), Qt::AlignVCenter | Qt::AlignLeft, leftLabel);
  p.setPen(theme.text.darker(150));
  p.drawText(QRect(w - 128, 0, 118, h), Qt::AlignVCenter | Qt::AlignRight, rightLabel);
 }

 void ArtifactTimelineScrubBar::mousePressEvent(QMouseEvent* event)
 {
  if (!impl_->interactiveSeekingEnabled_) {
   event->ignore();
   return;
  }
  if (event->button() == Qt::LeftButton) {
   if (impl_->isPlaying_ && impl_->seekLockDuringPlayback_) {
    event->ignore();
    return;
   }

   int newFrame = impl_->resolveXToFrame(event->pos().x(), width());
   newFrame = qBound(0, newFrame, impl_->totalFrames_ - 1);
   if (impl_->currentFrame_.framePosition() != newFrame) {
    impl_->currentFrame_ = FramePosition(newFrame);
    impl_->visualFrame_ = static_cast<double>(newFrame);
    update();
    frameChanged(impl_->currentFrame_);
   }

   const int currentX = impl_->resolveFrameToX(impl_->currentFrame_.framePosition(), width());
   const int handleHalfWidth = impl_->handleWidth_ / 2;
   const bool onHandle = qAbs(event->pos().x() - currentX) <= handleHalfWidth + 3 &&
    event->pos().y() >= 0 && event->pos().y() <= impl_->handleHeight_ + 4;
   if (onHandle) {
    impl_->dragging_ = true;
    frameDragStarted();
   } else {
    impl_->dragging_ = false;
   }
   event->accept();
  }
 }

 void ArtifactTimelineScrubBar::mouseMoveEvent(QMouseEvent* event)
 {
  if (!impl_->interactiveSeekingEnabled_) {
   event->ignore();
   return;
  }
  if (impl_->dragging_) {
   int newFrame = impl_->resolveXToFrame(event->pos().x(), width());
   newFrame = qBound(0, newFrame, impl_->totalFrames_ - 1);

   if (impl_->currentFrame_.framePosition() != newFrame) {
    impl_->currentFrame_ = FramePosition(newFrame);
    impl_->visualFrame_ = static_cast<double>(newFrame);
    update();
    frameChanged(impl_->currentFrame_);
   }
   event->accept();
  } else {
   const int currentX = impl_->resolveFrameToX(impl_->currentFrame_.framePosition(), width());
   const int handleHalfWidth = impl_->handleWidth_ / 2;

   if (qAbs(event->pos().x() - currentX) <= handleHalfWidth + 3 &&
    event->pos().y() >= 0 && event->pos().y() <= impl_->handleHeight_ + 4) {
    setCursor(Qt::PointingHandCursor);
    impl_->hover_ = true;
   } else {
    setCursor(Qt::ArrowCursor);
    impl_->hover_ = false;
   }
   update();
  }
 }

 void ArtifactTimelineScrubBar::mouseReleaseEvent(QMouseEvent* event)
 {
  if (!impl_->interactiveSeekingEnabled_) {
   event->ignore();
   return;
  }
  if (event->button() == Qt::LeftButton && impl_->dragging_) {
   impl_->dragging_ = false;
   impl_->hover_ = false;
   frameDragFinished();
   event->accept();
   update();
  }
 }
}
