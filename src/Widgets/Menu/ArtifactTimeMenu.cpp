module;
#include <utility>
#include <QAction>
#include <QDockWidget>
#include <QIcon>
#include <QMenu>
#include <QRect>
#include <QWidget>
#include <QString>
#include <QWidget>
#include <wobjectimpl.h>
#include <vector>
#include <QVector>
#include <cmath>
#include <memory>
#include <algorithm>

#include "../../../include/Widgets/ArtifactMenuBarOpaqueAccess.hpp"
module Menu.Time;
import Translation.Manager;

import Event.Bus;
import Artifact.Event.Playback.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Service.Playback;
import Artifact.Widgets.PlaybackControlWidget;
import Utils.Path;
import Artifact.Event.Timeline.Edit.Types;
import Artifact.Layers.Selection.Manager;
import Artifact.Service.Project;
import Artifact.Layer.Abstract;
import Artifact.Composition.Abstract;
import Undo.UndoManager;
import Time.TimeRemap;
import Frame.Position;

namespace Artifact {

namespace {
QDockWidget* findDockByTitle(QWidget* window, const QString& title)
{
 if (!window) return nullptr;
 const auto docks = window->findChildren<QDockWidget*>();
 for (QDockWidget* dock : docks) {
  if (dock && dock->windowTitle() == title) {
   return dock;
  }
 }
 return nullptr;
}

void setDockVisible(QWidget* window, const QString& title, bool visible)
{
 auto* dock = findDockByTitle(window, title);
 if (!dock) return;
 dock->setVisible(visible);
 if (visible) dock->raise();
}

void activateDock(QWidget* window, const QString& title)
{
 auto* dock = findDockByTitle(window, title);
 if (!dock) return;
 dock->setVisible(true);
 dock->raise();
 dock->activateWindow();
}

void addFloatingDock(QWidget* window, const QString& title,
                     const QString& dockId, QWidget* widget,
                     const QRect& floatingGeometry)
{
 if (!window || !widget) return;
 auto* dock = new QDockWidget(title, window);
 dock->setObjectName(dockId);
 dock->setWidget(widget);
 dock->setFloating(true);
 dock->setGeometry(floatingGeometry);
 dock->show();
}

ArtifactPlaybackService* playbackService()
{
 return ArtifactPlaybackService::instance();
}
}

W_OBJECT_IMPL(ArtifactTimeMenu)

class ArtifactTimeMenu::Impl {
public:
  explicit Impl(ArtifactTimeMenu* menu);
  ~Impl() = default;

  ArtifactTimeMenu* menu_ = nullptr;
  QAction* showControlAction = nullptr;
  QAction* playPauseAction = nullptr;
  QAction* stopAction = nullptr;
  QAction* stepBackwardAction = nullptr;
  QAction* stepForwardAction = nullptr;
  QAction* seekStartAction = nullptr;
  QAction* seekEndAction = nullptr;
  QAction* prevMarkerAction = nullptr;
  QAction* nextMarkerAction = nullptr;
  QAction* setInPointAction = nullptr;
  QAction* setOutPointAction = nullptr;
  QAction* clearInOutAction = nullptr;
  QAction* loopAction = nullptr;
  std::vector<ArtifactCore::EventBus::Subscription> eventBusSubscriptions_;

  void handleProjectOpened();
  void handleCompositionOpened();
  void handleCompositionClosed();
  void handleProjectClosed();
  void showPlaybackControl();
  void refreshState();
};

ArtifactTimeMenu::Impl::Impl(ArtifactTimeMenu* menu)
  : menu_(menu)
{
  menu_->setSeparatorsCollapsible(true);
  menu_->setMinimumWidth(220);

  showControlAction = menu_->addAction("Playback Control...");
  showControlAction->setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/timemenu_control.svg")));
  showControlAction->setStatusTip(QStringLiteral("Open the playback control panel."));
  showControlAction->setToolTip(QStringLiteral("Playback Control Panel"));
  showControlAction->setStatusTip(QStringLiteral("Open the playback control panel."));

  playPauseAction = menu_->addAction(TranslationManager::instance().tr(QStringLiteral("menu.time.play"), QStringLiteral("再生")));
  playPauseAction->setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/timemenu_play.svg")));
  playPauseAction->setStatusTip(QStringLiteral("Space toggles playback. J/K/L controls shuttle playback."));
  playPauseAction->setToolTip(QStringLiteral("Play or Pause"));
  playPauseAction->setStatusTip(QStringLiteral("Space toggles playback. J/K/L controls shuttle playback."));
  stopAction = menu_->addAction(TranslationManager::instance().tr(QStringLiteral("menu.time.stop"), QStringLiteral("停止")));
  stopAction->setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/timemenu_stop.svg")));
  stopAction->setStatusTip(QStringLiteral("Stop playback and return shuttle speed to zero."));
  stopAction->setToolTip(QStringLiteral("Stop Playback"));
  stopAction->setStatusTip(QStringLiteral("Stop playback and return shuttle speed to zero."));

  menu_->addSeparator();
  stepBackwardAction = menu_->addAction(TranslationManager::instance().tr(QStringLiteral("menu.time.step_backward"), QStringLiteral("1 フレーム戻る")));
  stepBackwardAction->setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/timemenu_step_backward.svg")));
  stepBackwardAction->setStatusTip(QStringLiteral("Left Arrow steps back one frame. J shuttles reverse."));
  stepBackwardAction->setToolTip(QStringLiteral("Step Back One Frame"));
  stepBackwardAction->setStatusTip(QStringLiteral("Left Arrow steps back one frame. J shuttles reverse."));
  stepForwardAction = menu_->addAction(TranslationManager::instance().tr(QStringLiteral("menu.time.step_forward"), QStringLiteral("1 フレーム進む")));
  stepForwardAction->setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/timemenu_step_forward.svg")));
  stepForwardAction->setStatusTip(QStringLiteral("Right Arrow steps forward one frame. L shuttles forward."));
  stepForwardAction->setToolTip(QStringLiteral("Step Forward One Frame"));
  stepForwardAction->setStatusTip(QStringLiteral("Right Arrow steps forward one frame. L shuttles forward."));

  seekStartAction = menu_->addAction(TranslationManager::instance().tr(QStringLiteral("menu.time.seek_start"), QStringLiteral("先頭へ移動")));
  seekStartAction->setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/timemenu_seek_start.svg")));
  seekStartAction->setToolTip(QStringLiteral("Go to Start"));
  seekStartAction->setStatusTip(QStringLiteral("Move the playhead to the start"));
  seekEndAction = menu_->addAction(TranslationManager::instance().tr(QStringLiteral("menu.time.seek_end"), QStringLiteral("末尾へ移動")));
  seekEndAction->setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/timemenu_seek_end.svg")));
  seekEndAction->setToolTip(QStringLiteral("Go to End"));
  seekEndAction->setStatusTip(QStringLiteral("Move the playhead to the end"));

  menu_->addSeparator();
  prevMarkerAction = menu_->addAction(TranslationManager::instance().tr(QStringLiteral("menu.time.prev_marker"), QStringLiteral("前のマーカーへ")));
  prevMarkerAction->setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/timemenu_marker_previous.svg")));
  prevMarkerAction->setToolTip(QStringLiteral("Go to Previous Marker"));
  prevMarkerAction->setStatusTip(QStringLiteral("Move the playhead to the previous marker"));
  nextMarkerAction = menu_->addAction(TranslationManager::instance().tr(QStringLiteral("menu.time.next_marker"), QStringLiteral("次のマーカーへ")));
  nextMarkerAction->setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/timemenu_marker_next.svg")));
  nextMarkerAction->setToolTip(QStringLiteral("Go to Next Marker"));
  nextMarkerAction->setStatusTip(QStringLiteral("Move the playhead to the next marker"));

  menu_->addSeparator();
  setInPointAction = menu_->addAction(TranslationManager::instance().tr(QStringLiteral("menu.time.set_in_point"), QStringLiteral("In Point を現在位置に設定")));
  setInPointAction->setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/timemenu_in_point.svg")));
  setInPointAction->setToolTip(QStringLiteral("Set In Point Here"));
  setInPointAction->setStatusTip(QStringLiteral("Set the in point at the current playhead position"));
  setOutPointAction = menu_->addAction(TranslationManager::instance().tr(QStringLiteral("menu.time.set_out_point"), QStringLiteral("Out Point を現在位置に設定")));
  setOutPointAction->setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/timemenu_out_point.svg")));
  setOutPointAction->setToolTip(QStringLiteral("Set Out Point Here"));
  setOutPointAction->setStatusTip(QStringLiteral("Set the out point at the current playhead position"));
  clearInOutAction = menu_->addAction(TranslationManager::instance().tr(QStringLiteral("menu.time.clear_in_out"), QStringLiteral("In/Out をクリア")));
  clearInOutAction->setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/timemenu_clear_in_out.svg")));
  clearInOutAction->setToolTip(QStringLiteral("Clear In and Out Points"));
  clearInOutAction->setStatusTip(QStringLiteral("Clear the in and out points"));
  loopAction = menu_->addAction(TranslationManager::instance().tr(QStringLiteral("menu.time.loop"), QStringLiteral("ループ再生")));
  loopAction->setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/timemenu_loop.svg")));
  loopAction->setCheckable(true);
  loopAction->setStatusTip(QStringLiteral("Alt+L toggles loop playback."));
  loopAction->setToolTip(QStringLiteral("Loop Playback"));
  loopAction->setStatusTip(QStringLiteral("Alt+L toggles loop playback."));

  QObject::connect(showControlAction, &QAction::triggered, menu_, [this]() {
    showPlaybackControl();
  });
  QObject::connect(playPauseAction, &QAction::triggered, menu_, [this]() {
    if (auto* svc = playbackService()) {
      svc->togglePlayPause();
    }
  });
  QObject::connect(stopAction, &QAction::triggered, menu_, [this]() {
    if (auto* svc = playbackService()) {
      svc->stop();
    }
  });
  QObject::connect(stepBackwardAction, &QAction::triggered, menu_, [this]() {
    if (auto* svc = playbackService()) {
      svc->goToPreviousFrame();
    }
  });
  QObject::connect(stepForwardAction, &QAction::triggered, menu_, [this]() {
    if (auto* svc = playbackService()) {
      svc->goToNextFrame();
    }
  });
  QObject::connect(seekStartAction, &QAction::triggered, menu_, [this]() {
    if (auto* svc = playbackService()) {
      svc->goToStartFrame();
    }
  });
  QObject::connect(seekEndAction, &QAction::triggered, menu_, [this]() {
    if (auto* svc = playbackService()) {
      svc->goToEndFrame();
    }
  });
  QObject::connect(prevMarkerAction, &QAction::triggered, menu_, [this]() {
    if (auto* svc = playbackService()) {
      svc->goToPreviousMarker();
    }
  });
  QObject::connect(nextMarkerAction, &QAction::triggered, menu_, [this]() {
    if (auto* svc = playbackService()) {
      svc->goToNextMarker();
    }
  });
  QObject::connect(setInPointAction, &QAction::triggered, menu_, [this]() {
    if (auto* svc = playbackService()) {
      svc->setInPointAtCurrentFrame();
    }
  });
  QObject::connect(setOutPointAction, &QAction::triggered, menu_, [this]() {
    if (auto* svc = playbackService()) {
      svc->setOutPointAtCurrentFrame();
    }
  });
  QObject::connect(clearInOutAction, &QAction::triggered, menu_, [this]() {
    if (auto* svc = playbackService()) {
      svc->clearInOutPoints();
    }
  });
  QObject::connect(loopAction, &QAction::triggered, menu_, [this](bool checked) {
    if (auto* svc = playbackService()) {
      svc->setLooping(checked);
    }
  });

  QObject::connect(menu_, &QMenu::aboutToShow, menu_, [this]() {
    refreshState();
  });

  auto& eventBus = ArtifactCore::globalEventBus();
  eventBusSubscriptions_.push_back(eventBus.subscribe<PlaybackStateChangedEvent>(
      [this](const PlaybackStateChangedEvent&) { refreshState(); }));
  eventBusSubscriptions_.push_back(eventBus.subscribe<PlaybackLoopingChangedEvent>(
      [this](const PlaybackLoopingChangedEvent&) { refreshState(); }));
  eventBusSubscriptions_.push_back(eventBus.subscribe<PlaybackCompositionChangedEvent>(
      [this](const PlaybackCompositionChangedEvent&) { refreshState(); }));
  eventBusSubscriptions_.push_back(eventBus.subscribe<ProjectChangedEvent>(
      [this](const ProjectChangedEvent&) { refreshState(); }));
}

void ArtifactTimeMenu::Impl::showPlaybackControl()
{
  if (auto* mw = qobject_cast<QWidget*>(menu_ ? menu_->window() : nullptr)) {
    const QString dockTitle = QStringLiteral("Playback Control");
    if (findDockByTitle(mw, dockTitle)) {
      setDockVisible(mw, dockTitle, true);
      activateDock(mw, dockTitle);
      return;
    }
    auto* widget = new ArtifactPlaybackControlWidget(mw);
    addFloatingDock(mw, dockTitle, QStringLiteral("PlaybackControl"), widget,
                    QRect(120, 828, 720, 210));
    return;
  }

  auto* widget = new ArtifactPlaybackControlWidget(nullptr);
  widget->setAttribute(Qt::WA_DeleteOnClose, true);
  widget->setWindowTitle(QStringLiteral("Playback Control"));
  widget->show();
  widget->raise();
  widget->activateWindow();
}

void ArtifactTimeMenu::Impl::refreshState()
{
  auto* svc = playbackService();
  const bool hasPlayback = svc && static_cast<bool>(svc->currentComposition());

  if (showControlAction) {
    showControlAction->setEnabled(true);
  }
  if (playPauseAction) {
    playPauseAction->setEnabled(hasPlayback);
    playPauseAction->setText(svc && svc->isPlaying() ? TranslationManager::instance().tr(QStringLiteral("menu.time.pause"), QStringLiteral("一時停止"))
                                                     : TranslationManager::instance().tr(QStringLiteral("menu.time.play"), QStringLiteral("再生")));
  }
  if (stopAction) {
    stopAction->setEnabled(hasPlayback);
  }
  if (stepBackwardAction) {
    stepBackwardAction->setEnabled(hasPlayback);
  }
  if (stepForwardAction) {
    stepForwardAction->setEnabled(hasPlayback);
  }
  if (seekStartAction) {
    seekStartAction->setEnabled(hasPlayback);
  }
  if (seekEndAction) {
    seekEndAction->setEnabled(hasPlayback);
  }
  if (prevMarkerAction) {
    prevMarkerAction->setEnabled(hasPlayback);
  }
  if (nextMarkerAction) {
    nextMarkerAction->setEnabled(hasPlayback);
  }
  if (setInPointAction) {
    setInPointAction->setEnabled(hasPlayback);
  }
  if (setOutPointAction) {
    setOutPointAction->setEnabled(hasPlayback);
  }
  if (clearInOutAction) {
    clearInOutAction->setEnabled(hasPlayback);
  }
  if (loopAction) {
    loopAction->setEnabled(hasPlayback);
    loopAction->setChecked(svc && svc->isLooping());
  }
}

void ArtifactTimeMenu::Impl::handleProjectOpened()
{
  refreshState();
}

void ArtifactTimeMenu::Impl::handleCompositionOpened()
{
  refreshState();
}

void ArtifactTimeMenu::Impl::handleCompositionClosed()
{
  refreshState();
}

void ArtifactTimeMenu::Impl::handleProjectClosed()
{
  refreshState();
}

ArtifactTimeMenu::ArtifactTimeMenu(QWidget* parent /*= nullptr*/)
  :QMenu(parent),impl_(new Impl(this))
{
  setTitle(TranslationManager::instance().tr(QStringLiteral("menu.time.label"), QStringLiteral("時間(&T)")));
  setIcon(QIcon(ArtifactCore::resolveIconPath("Studio/menubar_time.svg")));
  impl_->refreshState();
}

ArtifactTimeMenu::~ArtifactTimeMenu()
{
  delete impl_;
}

}

extern "C++" QMenu*
Artifact::applicationCreateTimeMenuForWindow(QWidget* parent)
{
 return new Artifact::ArtifactTimeMenu(parent);
}


namespace Artifact {
namespace {
ArtifactAbstractLayerPtr activeTimelineLayer()
{
 auto* selection = ArtifactLayerSelectionManager::instance();
 return selection ? selection->currentLayer() : ArtifactAbstractLayerPtr{};
}

ArtifactCompositionPtr currentComposition()
{
 auto* service = ArtifactProjectService::instance();
 return service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
}

struct TimeRemapSnapshot {
 bool enabled = false;
 ArtifactCore::FrameBlendMode blendMode = ArtifactCore::FrameBlendMode::None;
 float blendAmount = 0.0f;
 QVector<ArtifactCore::TimeRemapKeyframe> keys;
 qint64 outPoint = 0;
 bool stopMotionEnabled = false;
 double stopMotionFrameRate = 12.0;
};

TimeRemapSnapshot captureTimeRemap(const ArtifactAbstractLayerPtr& layer)
{
 TimeRemapSnapshot snapshot;
 if (!layer) return snapshot;
 snapshot.enabled = layer->isTimeRemapEnabled();
 snapshot.blendMode = layer->timeRemapFrameBlendMode();
 snapshot.blendAmount = layer->timeRemapFrameBlendAmount();
 snapshot.keys = layer->timeRemapKeys();
 snapshot.outPoint = layer->outPoint().framePosition();
 snapshot.stopMotionEnabled = layer->isStopMotionSamplingEnabled();
 snapshot.stopMotionFrameRate = layer->stopMotionSamplingFrameRate();
 return snapshot;
}

bool applyTimeRemap(const ArtifactAbstractLayerPtr& layer,
                    const TimeRemapSnapshot& snapshot)
{
 if (!layer) return false;
 layer->setTimeRemapKeys(snapshot.keys);
 layer->setTimeRemapFrameBlend(snapshot.blendMode, snapshot.blendAmount);
 layer->setTimeRemapEnabled(snapshot.enabled);
 layer->setOutPoint(ArtifactCore::FramePosition(snapshot.outPoint));
 layer->setStopMotionSamplingFrameRate(snapshot.stopMotionFrameRate);
 layer->setStopMotionSamplingEnabled(snapshot.stopMotionEnabled);
 return true;
}

class TimeRemapSnapshotCommand final : public UndoCommand {
public:
 TimeRemapSnapshotCommand(ArtifactAbstractLayerPtr layer, TimeRemapSnapshot before,
                          TimeRemapSnapshot after, QString label)
     : layer_(std::move(layer)), before_(std::move(before)),
       after_(std::move(after)), label_(std::move(label)) {}

 void undo() override { lastOperationSucceeded_ = applyTimeRemap(layer_, before_); }
 void redo() override { lastOperationSucceeded_ = applyTimeRemap(layer_, after_); }
 bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }
 QString label() const override { return label_; }
 size_t estimatedMemoryBytes() const override {
  return sizeof(*this) + static_cast<size_t>(before_.keys.size() + after_.keys.size()) *
      sizeof(ArtifactCore::TimeRemapKeyframe);
 }

private:
 ArtifactAbstractLayerPtr layer_;
 TimeRemapSnapshot before_;
 TimeRemapSnapshot after_;
 QString label_;
 bool lastOperationSucceeded_ = false;
};
}

class MenuBarTimeRemapCommandSubscriptions {
public:
 std::vector<ArtifactCore::EventBus::Subscription> values;
};

extern "C++" void* applicationSubscribeMenuBarTimeRemapCommandForWindow() {
 auto* subscriptions = new MenuBarTimeRemapCommandSubscriptions;
 auto& eventBus = ArtifactCore::globalEventBus();
subscriptions->values.push_back(
     eventBus.subscribe<TimelineTimeRemapCommandRequestedEvent>(
         [](const TimelineTimeRemapCommandRequestedEvent& event) {
          auto layer = activeTimelineLayer();
          if (!layer) {
           return;
          }
          const TimeRemapSnapshot before = captureTimeRemap(layer);
          TimeRemapSnapshot after = before;
          switch (event.kind) {
          case TimelineTimeRemapCommandKind::Enable:
           after.enabled = true;
           break;
          case TimelineTimeRemapCommandKind::Freeze: {
           auto comp = currentComposition();
           if (!comp) {
            return;
           }
           const int64_t compFrame = comp->framePosition().framePosition();
           const int64_t sourceFrame = static_cast<int64_t>(
               std::llround(layer->getSourceFrameAtCompFrame(compFrame)));
           after.enabled = true;
           // Non-destructive freeze (AE improvement): keep existing keys,
           // insert/overwrite a single Hold key at CTI instead of clearing.
           ArtifactCore::TimeRemapKeyframe key;
           const double fps = std::max(1.0, static_cast<double>(comp->frameRate().framerate()));
           key.outputTime = static_cast<double>(compFrame) / fps;
           key.sourceTime = static_cast<double>(sourceFrame) / fps;
           key.interpolation = ArtifactCore::TimeRemapKeyframe::Interpolation::Hold;
           QVector<ArtifactCore::TimeRemapKeyframe> merged;
           merged.reserve(after.keys.size() + 1);
           for (const auto& existing : after.keys) {
            if (existing.outputTime != key.outputTime) {
             merged.append(existing);
            }
           }
           merged.append(key);
           std::sort(merged.begin(), merged.end(),
               [](const ArtifactCore::TimeRemapKeyframe& a,
                  const ArtifactCore::TimeRemapKeyframe& b) {
                return a.outputTime < b.outputTime;
               });
           after.keys = merged;
           break;
          }
          case TimelineTimeRemapCommandKind::Reverse: {
           auto comp = currentComposition();
           if (!comp) {
            return;
           }
           const int64_t compFrame = comp->framePosition().framePosition();
           const int64_t clipStartSourceFrame = layer->startTime().framePosition();
           const int64_t clipFrameCount = std::max<int64_t>(
               1, layer->outPoint().framePosition() - layer->inPoint().framePosition());
           const int64_t clipEndSourceFrame = clipStartSourceFrame + clipFrameCount - 1;
           after.enabled = true;
           after.keys.clear();
           if (clipFrameCount <= 1) {
            ArtifactCore::TimeRemapKeyframe key;
            const double fps = std::max(1.0, static_cast<double>(comp->frameRate().framerate()));
            key.outputTime = static_cast<double>(compFrame) / fps;
            key.sourceTime = static_cast<double>(clipStartSourceFrame) / fps;
            key.interpolation = ArtifactCore::TimeRemapKeyframe::Interpolation::Hold;
            after.keys.append(key);
            break;
           }
           const double fps = std::max(1.0, static_cast<double>(comp->frameRate().framerate()));
           ArtifactCore::TimeRemapKeyframe first;
           first.outputTime = static_cast<double>(layer->inPoint().framePosition()) / fps;
           first.sourceTime = static_cast<double>(clipEndSourceFrame) / fps;
           ArtifactCore::TimeRemapKeyframe last;
           last.outputTime = static_cast<double>(layer->outPoint().framePosition() - 1) / fps;
           last.sourceTime = static_cast<double>(clipStartSourceFrame) / fps;
           after.keys.append(first);
           after.keys.append(last);
           break;
          }
          case TimelineTimeRemapCommandKind::SlowHalf:
          case TimelineTimeRemapCommandKind::SlowQuarter: {
           auto comp = currentComposition();
           if (!comp) return;
           const double speed = event.kind == TimelineTimeRemapCommandKind::SlowHalf ? 0.5 : 0.25;
           const qint64 oldIn = layer->inPoint().framePosition();
           const qint64 oldOut = layer->outPoint().framePosition();
           const qint64 sourceDuration = std::max<qint64>(1, oldOut - oldIn);
           const qint64 stretchedDuration = std::max<qint64>(
               1, static_cast<qint64>(std::ceil(static_cast<double>(sourceDuration) / speed)));
           const double fps = std::max(1.0, static_cast<double>(comp->frameRate().framerate()));
           after.enabled = true;
           after.keys.clear();
           after.outPoint = oldIn + stretchedDuration;
           ArtifactCore::TimeRemapKeyframe first;
           first.outputTime = static_cast<double>(oldIn) / fps;
           first.sourceTime = static_cast<double>(layer->startTime().framePosition()) / fps;
           ArtifactCore::TimeRemapKeyframe last;
           last.outputTime = static_cast<double>(after.outPoint - 1) / fps;
           last.sourceTime = static_cast<double>(
               layer->startTime().framePosition() + sourceDuration - 1) / fps;
           after.keys.append(first);
           after.keys.append(last);
           after.blendMode = ArtifactCore::FrameBlendMode::FrameMix;
           after.blendAmount = speed <= 0.25 ? 0.85f : 0.65f;
           break;
          }
          case TimelineTimeRemapCommandKind::StopMotion12Fps:
          case TimelineTimeRemapCommandKind::StopMotion8Fps:
          case TimelineTimeRemapCommandKind::StopMotion4Fps: {
           after.stopMotionEnabled = true;
           after.stopMotionFrameRate =
               event.kind == TimelineTimeRemapCommandKind::StopMotion12Fps
                   ? 12.0
                   : event.kind == TimelineTimeRemapCommandKind::StopMotion8Fps ? 8.0 : 4.0;
           break;
          }
          }
          if (auto* undo = UndoManager::instance()) {
           undo->push(std::make_unique<TimeRemapSnapshotCommand>(
               layer, before, std::move(after), QStringLiteral("Edit Time Remap")));
          } else {
           applyTimeRemap(layer, after);
          }
         }));
 return subscriptions;
}

extern "C++" void applicationDestroyMenuBarTimeRemapCommandSubscriptionForWindow(
    void* handle) {
 delete static_cast<MenuBarTimeRemapCommandSubscriptions*>(handle);
}
} // namespace Artifact
