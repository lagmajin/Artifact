module;

#include <QKeySequence>
#include <QDebug>
#include <QInputDialog>
#include <QJsonObject>
#include <wobjectimpl.h>

#include <iostream>
#include <vector>
#include <string>
#include <map>
#include <unordered_map>
#include <set>
#include <unordered_set>
#include <memory>
#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <utility>
#include <array>
#include <mutex>
#include <thread>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <variant>
#include <any>
#include <atomic>
#include <condition_variable>
#include <queue>
#include <deque>
#include <list>
#include <tuple>
#include <numeric>
#include <regex>
#include <random>
module Artifact.Service.PlaybackShortcuts;




import Frame.Position;
import Artifact.Composition.InOutPoints;
import Artifact.Composition.PlaybackController;
import Artifact.Service.ActiveContext;
import Artifact.Service.Playback;
import Input.Operator;
import Undo.UndoManager;
import Artifact.Event.Playback.Types;
import Event.Bus;

namespace Artifact {

W_OBJECT_IMPL(ArtifactPlaybackShortcuts)

static void publishPlaybackShortcutExecuted(const QString& actionId)
{
    ArtifactCore::globalEventBus().publish<PlaybackShortcutExecutedEvent>(
        {actionId});
}

static void bindActionCallback(ArtifactCore::ActionManager* actionManager,
                               const QString& actionId,
                               const std::function<void()>& callback)
{
    if (!actionManager || !callback) {
        return;
    }

    if (auto* action = actionManager->getAction(actionId)) {
        action->setExecuteCallback([callback](const QVariantMap&) {
            callback();
        });
    }
}

// ==================== Impl ====================

class ArtifactPlaybackShortcuts::Impl {
public:
    ArtifactCompositionPlaybackController* controller_ = nullptr;
    ArtifactInOutPoints* inOutPoints_ = nullptr;
    InputOperator* inputOperator_ = nullptr;
    bool enabled_ = true;
    QString activeContext_ = "Workspace.Timeline";
    
    // Action IDs
    static inline const QString ACTION_PLAY_PAUSE = "playback.play_pause";
    static inline const QString ACTION_PLAY = "playback.play";
    static inline const QString ACTION_PAUSE = "playback.pause";
    static inline const QString ACTION_STOP = "playback.stop";
    static inline const QString ACTION_GOTO_START = "playback.goto_start";
    static inline const QString ACTION_GOTO_END = "playback.goto_end";
    static inline const QString ACTION_SHUTTLE_FORWARD = "playback.shuttle_forward";
    static inline const QString ACTION_SHUTTLE_REVERSE = "playback.shuttle_reverse";
    static inline const QString ACTION_SHUTTLE_STOP = "playback.shuttle_stop";
    static inline const QString ACTION_NEXT_FRAME = "playback.next_frame";
    static inline const QString ACTION_PREV_FRAME = "playback.prev_frame";
    
    static inline const QString ACTION_SET_IN_POINT = "playback.set_in_point";
    static inline const QString ACTION_SET_OUT_POINT = "playback.set_out_point";
    static inline const QString ACTION_CLEAR_IN_POINT = "playback.clear_in_point";
    static inline const QString ACTION_CLEAR_OUT_POINT = "playback.clear_out_point";
    static inline const QString ACTION_CLEAR_IN_OUT = "playback.clear_in_out";
    static inline const QString ACTION_GOTO_IN_POINT = "playback.goto_in_point";
    static inline const QString ACTION_GOTO_OUT_POINT = "playback.goto_out_point";
    static inline const QString ACTION_MOVE_WORK_AREA = "playback.move_work_area";
    
    static inline const QString ACTION_ADD_MARKER = "playback.add_marker";
    static inline const QString ACTION_ADD_CHAPTER = "playback.add_chapter";
    static inline const QString ACTION_NEXT_MARKER = "playback.next_marker";
    static inline const QString ACTION_PREV_MARKER = "playback.prev_marker";
    static inline const QString ACTION_NEXT_CHAPTER = "playback.next_chapter";
    static inline const QString ACTION_PREV_CHAPTER = "playback.prev_chapter";
    static inline const QString ACTION_DELETE_MARKER = "playback.delete_marker";
    static inline const QString ACTION_GOTO_FRAME = "playback.goto_frame";
    static inline const QString ACTION_CLEAR_MARKERS = "playback.clear_markers";
    
    static inline const QString ACTION_SPEED_NORMAL = "playback.speed_normal";
    static inline const QString ACTION_SPEED_HALF = "playback.speed_half";
    static inline const QString ACTION_SPEED_DOUBLE = "playback.speed_double";
    static inline const QString ACTION_TOGGLE_LOOP = "playback.toggle_loop";
};

// ==================== Implementation ====================

ArtifactPlaybackShortcuts::ArtifactPlaybackShortcuts(QObject* parent)
    : QObject(parent)
    , impl_(new Impl())
{
    // Get input operator instance
    impl_->inputOperator_ = InputOperator::instance();
    
    // Register all actions with ActionManager
    auto* am = ActionManager::instance();
    
    // Playback actions
    am->registerAction(Impl::ACTION_PLAY_PAUSE, "Play/Pause", "Toggle playback");
    am->registerAction(Impl::ACTION_PLAY, "Play", "Start playback");
    am->registerAction(Impl::ACTION_PAUSE, "Pause", "Pause playback");
    am->registerAction(Impl::ACTION_STOP, "Stop", "Stop playback and go to start");
    am->registerAction(Impl::ACTION_GOTO_START, "Go to Start", "Go to start frame");
    am->registerAction(Impl::ACTION_GOTO_END, "Go to End", "Go to end frame");
    am->registerAction(Impl::ACTION_SHUTTLE_FORWARD, "Shuttle Forward", "Shuttle playback forward", "Playback");
    am->registerAction(Impl::ACTION_SHUTTLE_REVERSE, "Shuttle Reverse", "Shuttle playback reverse", "Playback");
    am->registerAction(Impl::ACTION_SHUTTLE_STOP, "Shuttle Stop", "Stop shuttle playback", "Playback");
    am->registerAction(Impl::ACTION_NEXT_FRAME, "Next Frame", "Go to next frame");
    am->registerAction(Impl::ACTION_PREV_FRAME, "Previous Frame", "Go to previous frame");
    
    // In/Out point actions
    am->registerAction(Impl::ACTION_SET_IN_POINT, "Set In Point", "Set in point at current frame", "Markers");
    am->registerAction(Impl::ACTION_SET_OUT_POINT, "Set Out Point", "Set out point at current frame", "Markers");
    am->registerAction(Impl::ACTION_CLEAR_IN_POINT, "Clear In Point", "Clear in point", "Markers");
    am->registerAction(Impl::ACTION_CLEAR_OUT_POINT, "Clear Out Point", "Clear out point", "Markers");
    am->registerAction(Impl::ACTION_CLEAR_IN_OUT, "Clear In/Out Points", "Clear both points", "Markers");
    am->registerAction(Impl::ACTION_GOTO_IN_POINT, "Go to In Point", "Jump to in point", "Navigation");
    am->registerAction(Impl::ACTION_GOTO_OUT_POINT, "Go to Out Point", "Jump to out point", "Navigation");
    am->registerAction(Impl::ACTION_MOVE_WORK_AREA, "Move Work Area", "Move work area to current frame", "Timeline");
    
    // Marker actions
    am->registerAction(Impl::ACTION_ADD_MARKER, "Add Marker", "Add marker at current frame", "Markers");
    am->registerAction(Impl::ACTION_ADD_CHAPTER, "Add Chapter", "Add chapter marker", "Markers");
    am->registerAction(Impl::ACTION_NEXT_MARKER, "Next Marker", "Go to next marker", "Navigation");
    am->registerAction(Impl::ACTION_PREV_MARKER, "Previous Marker", "Go to previous marker", "Navigation");
    am->registerAction(Impl::ACTION_NEXT_CHAPTER, "Next Chapter", "Go to next chapter", "Navigation");
    am->registerAction(Impl::ACTION_PREV_CHAPTER, "Previous Chapter", "Go to previous chapter", "Navigation");
    am->registerAction(Impl::ACTION_DELETE_MARKER, "Delete Marker", "Delete marker at current frame", "Markers");
    auto* gotoFrameAction = am->createAction(Impl::ACTION_GOTO_FRAME,
                                             "Go to Frame",
                                             "Prompt for a frame number and jump there",
                                             [this]() {
                         int currentFrame = 0;
                         int maxFrame = 999999;
                         if (auto* service = ArtifactPlaybackService::instance()) {
                             currentFrame = static_cast<int>(service->currentFrame().framePosition());
                             maxFrame = static_cast<int>(service->playableEndFrame().framePosition());
                         } else if (impl_->controller_) {
                             currentFrame = static_cast<int>(impl_->controller_->currentFrame().framePosition());
                             maxFrame = static_cast<int>(impl_->controller_->frameRange().endPosition().framePosition());
                         }

                         const int upperBound = std::max(currentFrame, maxFrame);
                         bool ok = false;
                         const int frame = QInputDialog::getInt(nullptr,
                                                                QStringLiteral("Go to Frame"),
                                                                QStringLiteral("Frame:"),
                                                                currentFrame,
                                                                0,
                                                                upperBound,
                                                                1,
                                                                &ok);
                         if (ok) {
                             goToFrame(frame);
                         }
                     });
    gotoFrameAction->setCategory("Navigation");
    auto* clearMarkersAction = am->createAction(Impl::ACTION_CLEAR_MARKERS,
                                                 "Clear All Markers",
                                                 "Remove all markers and chapter markers",
                                                 [this]() {
                         clearAllMarkers();
                     });
    clearMarkersAction->setCategory("Markers");
    auto* moveWorkAreaAction = am->createAction(
        Impl::ACTION_MOVE_WORK_AREA,
        "Move Work Area",
        "Move work area to current frame",
        [this]() { moveWorkAreaToCurrentFrame(); });
    moveWorkAreaAction->setCategory("Timeline");
    
    // Speed actions
    am->registerAction(Impl::ACTION_SPEED_NORMAL, "Normal Speed", "Set playback speed to 100%", "Speed");
    am->registerAction(Impl::ACTION_SPEED_HALF, "Half Speed", "Set playback speed to 50%", "Speed");
    am->registerAction(Impl::ACTION_SPEED_DOUBLE, "Double Speed", "Set playback speed to 200%", "Speed");
    am->registerAction(Impl::ACTION_TOGGLE_LOOP, "Toggle Loop", "Toggle loop playback", "Playback");

    bindActionCallback(am, Impl::ACTION_PLAY_PAUSE, [this]() { playPause(); });
    bindActionCallback(am, Impl::ACTION_PLAY, [this]() { play(); });
    bindActionCallback(am, Impl::ACTION_PAUSE, [this]() { pause(); });
    bindActionCallback(am, Impl::ACTION_STOP, [this]() { stop(); });
    bindActionCallback(am, Impl::ACTION_GOTO_START, [this]() { goToStart(); });
    bindActionCallback(am, Impl::ACTION_GOTO_END, [this]() { goToEnd(); });
    bindActionCallback(am, Impl::ACTION_SHUTTLE_FORWARD, [this]() { shuttleForward(); });
    bindActionCallback(am, Impl::ACTION_SHUTTLE_REVERSE, [this]() { shuttleReverse(); });
    bindActionCallback(am, Impl::ACTION_SHUTTLE_STOP, [this]() { shuttleStop(); });
    bindActionCallback(am, Impl::ACTION_NEXT_FRAME, [this]() { nextFrame(); });
    bindActionCallback(am, Impl::ACTION_PREV_FRAME, [this]() { previousFrame(); });
    bindActionCallback(am, Impl::ACTION_SET_IN_POINT, [this]() { setInPoint(); });
    bindActionCallback(am, Impl::ACTION_SET_OUT_POINT, [this]() { setOutPoint(); });
    bindActionCallback(am, Impl::ACTION_CLEAR_IN_POINT, [this]() { clearInPoint(); });
    bindActionCallback(am, Impl::ACTION_CLEAR_OUT_POINT, [this]() { clearOutPoint(); });
    bindActionCallback(am, Impl::ACTION_CLEAR_IN_OUT, [this]() { clearInOutPoints(); });
    bindActionCallback(am, Impl::ACTION_GOTO_IN_POINT, [this]() { goToInPoint(); });
    bindActionCallback(am, Impl::ACTION_GOTO_OUT_POINT, [this]() { goToOutPoint(); });
    bindActionCallback(am, Impl::ACTION_ADD_MARKER, [this]() { addMarker(); });
    bindActionCallback(am, Impl::ACTION_ADD_CHAPTER, [this]() { addChapterMarker(); });
    bindActionCallback(am, Impl::ACTION_NEXT_MARKER, [this]() { goToNextMarker(); });
    bindActionCallback(am, Impl::ACTION_PREV_MARKER, [this]() { goToPreviousMarker(); });
    bindActionCallback(am, Impl::ACTION_NEXT_CHAPTER, [this]() { goToNextChapter(); });
    bindActionCallback(am, Impl::ACTION_PREV_CHAPTER, [this]() { goToPreviousChapter(); });
    bindActionCallback(am, Impl::ACTION_DELETE_MARKER, [this]() { deleteMarkerAtCurrent(); });
    bindActionCallback(am, Impl::ACTION_SPEED_NORMAL, [this]() { setSpeedNormal(); });
    bindActionCallback(am, Impl::ACTION_SPEED_HALF, [this]() { setSpeedHalf(); });
    bindActionCallback(am, Impl::ACTION_SPEED_DOUBLE, [this]() { setSpeedDouble(); });
    bindActionCallback(am, Impl::ACTION_TOGGLE_LOOP, [this]() { toggleLoop(); });
}

ArtifactPlaybackShortcuts::~ArtifactPlaybackShortcuts() = default;

void ArtifactPlaybackShortcuts::setup(ArtifactCompositionPlaybackController* controller,
                                      ArtifactInOutPoints* inOutPoints) {
    impl_->controller_ = controller;
    impl_->inOutPoints_ = inOutPoints;
    
    // Create keymap
    auto* keyMap = impl_->inputOperator_->addKeyMap("Playback", impl_->activeContext_);
    
    // Register default bindings
    registerDefaultBindings(keyMap);
}

void ArtifactPlaybackShortcuts::registerDefaultBindings(KeyMap* keyMap) {
    auto* am = ActionManager::instance();
    const auto kAlt = InputEvent::Modifiers(InputEvent::ModifierKey::LAlt)
                    | InputEvent::Modifiers(InputEvent::ModifierKey::RAlt);
    const auto kShift = InputEvent::Modifiers(InputEvent::ModifierKey::LShift)
                      | InputEvent::Modifiers(InputEvent::ModifierKey::RShift);
    const auto kCtrl = InputEvent::Modifiers(InputEvent::ModifierKey::LCtrl)
                     | InputEvent::Modifiers(InputEvent::ModifierKey::RCtrl);
    const auto kCtrlShift = kCtrl | kShift;
    
    // ==================== After Effects-like shortcuts ====================
    
    // Playback control
    keyMap->addBinding(Qt::Key_Space, InputEvent::Modifiers(),
                      am->getAction(Impl::ACTION_PLAY_PAUSE), "Play/Pause");
    
    keyMap->addBinding(Qt::Key_Space, kShift,
                      am->getAction(Impl::ACTION_PLAY), "Play");
    
    keyMap->addBinding(Qt::Key_Space, kCtrl,
                      am->getAction(Impl::ACTION_PAUSE), "Pause");
    
    keyMap->addBinding(Qt::Key_Enter, InputEvent::Modifiers(),
                      am->getAction(Impl::ACTION_GOTO_END), "Go to End");
    
    // Frame by frame
    keyMap->addBinding(Qt::Key_Right, InputEvent::Modifiers(),
                      am->getAction(Impl::ACTION_NEXT_FRAME), "Next Frame");
    keyMap->addBinding(Qt::Key_Left, InputEvent::Modifiers(),
                      am->getAction(Impl::ACTION_PREV_FRAME), "Previous Frame");
    
    // J/K/L shuttle (After Effects style)
    keyMap->addBinding(Qt::Key_J, InputEvent::Modifiers(),
                      am->getAction(Impl::ACTION_SHUTTLE_REVERSE), "Shuttle Left");
    keyMap->addBinding(Qt::Key_K, InputEvent::Modifiers(),
                      am->getAction(Impl::ACTION_SHUTTLE_STOP), "Shuttle Stop");
    keyMap->addBinding(Qt::Key_L, InputEvent::Modifiers(),
                      am->getAction(Impl::ACTION_SHUTTLE_FORWARD), "Shuttle Right");
    
    // ==================== In/Out Points ====================
    
    keyMap->addBinding(Qt::Key_I, InputEvent::Modifiers(),
                      am->getAction(Impl::ACTION_SET_IN_POINT), "Set In Point");
    keyMap->addBinding(Qt::Key_O, InputEvent::Modifiers(),
                      am->getAction(Impl::ACTION_SET_OUT_POINT), "Set Out Point");
    
    keyMap->addBinding(Qt::Key_I, kAlt,
                      am->getAction(Impl::ACTION_CLEAR_IN_POINT), "Clear In Point");
    keyMap->addBinding(Qt::Key_O, kAlt,
                      am->getAction(Impl::ACTION_CLEAR_OUT_POINT), "Clear Out Point");
    
    // Go to in/out
    keyMap->addBinding(Qt::Key_Home, InputEvent::Modifiers(),
                      am->getAction(Impl::ACTION_GOTO_IN_POINT), "Go to In Point");
    keyMap->addBinding(Qt::Key_End, InputEvent::Modifiers(),
                      am->getAction(Impl::ACTION_GOTO_OUT_POINT), "Go to Out Point");
    keyMap->addBinding(Qt::Key_W, kAlt,
                      am->getAction(Impl::ACTION_MOVE_WORK_AREA), "Move Work Area");
    
    // ==================== Markers ====================
    
    keyMap->addBinding(Qt::Key_M, InputEvent::Modifiers(),
                      am->getAction(Impl::ACTION_ADD_MARKER), "Add Marker");
    keyMap->addBinding(Qt::Key_M, kShift,
                      am->getAction(Impl::ACTION_NEXT_MARKER), "Next Marker");
    keyMap->addBinding(Qt::Key_M, kCtrlShift,
                      am->getAction(Impl::ACTION_PREV_MARKER), "Previous Marker");
    keyMap->addBinding(Qt::Key_G, kCtrl,
                      am->getAction(Impl::ACTION_GOTO_FRAME), "Go to Frame");
    keyMap->addBinding(Qt::Key_M, kCtrl | kAlt,
                      am->getAction(Impl::ACTION_CLEAR_MARKERS), "Clear All Markers");
    
    // Chapters
    keyMap->addBinding(Qt::Key_Return, kShift,
                      am->getAction(Impl::ACTION_NEXT_CHAPTER), "Next Chapter");

    // ==================== Playback Speed ====================

    keyMap->addBinding(Qt::Key_0, kCtrl,
                      am->getAction(Impl::ACTION_SPEED_NORMAL), "Normal Speed");
    keyMap->addBinding(Qt::Key_1, kCtrl,
                      am->getAction(Impl::ACTION_SPEED_HALF), "Half Speed");
    keyMap->addBinding(Qt::Key_2, kCtrl,
                      am->getAction(Impl::ACTION_SPEED_DOUBLE), "Double Speed");

    keyMap->addBinding(Qt::Key_L, kAlt,
                      am->getAction(Impl::ACTION_TOGGLE_LOOP), "Toggle Loop");
    
    // ==================== Scrubbing (drag on timeline) ====================
    // These would be bound to mouse drag events in actual implementation
    
    qDebug() << "Registered playback shortcuts";
}

void ArtifactPlaybackShortcuts::setEnabled(bool enabled) {
    impl_->enabled_ = enabled;
    if (impl_->inputOperator_) {
        impl_->inputOperator_->setEnabled(enabled);
    }
}

bool ArtifactPlaybackShortcuts::isEnabled() const {
    return impl_->enabled_;
}

void ArtifactPlaybackShortcuts::setActiveContext(const QString& context) {
    impl_->activeContext_ = context;
    if (impl_->inputOperator_) {
        impl_->inputOperator_->setActiveContext(context);
    }
}

QString ArtifactPlaybackShortcuts::activeContext() const {
    return impl_->activeContext_;
}

// ==================== Playback Actions ====================

void ArtifactPlaybackShortcuts::playPause() {
    if (auto* active = ArtifactActiveContextService::instance()) {
        active->togglePlayPause();
    } else if (auto* service = ArtifactPlaybackService::instance()) {
        service->togglePlayPause();
    } else if (impl_->controller_) {
        impl_->controller_->togglePlayPause();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_PLAY_PAUSE);
}

void ArtifactPlaybackShortcuts::play() {
    if (auto* active = ArtifactActiveContextService::instance()) {
        active->play();
    } else if (auto* service = ArtifactPlaybackService::instance()) {
        service->play();
    } else if (impl_->controller_) {
        impl_->controller_->play();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_PLAY);
}

void ArtifactPlaybackShortcuts::pause() {
    if (auto* active = ArtifactActiveContextService::instance()) {
        active->pause();
    } else if (auto* service = ArtifactPlaybackService::instance()) {
        service->pause();
    } else if (impl_->controller_) {
        impl_->controller_->pause();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_PAUSE);
}

void ArtifactPlaybackShortcuts::stop() {
    if (auto* active = ArtifactActiveContextService::instance()) {
        active->stop();
    } else if (auto* service = ArtifactPlaybackService::instance()) {
        service->stop();
    } else if (impl_->controller_) {
        impl_->controller_->stop();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_STOP);
}

void ArtifactPlaybackShortcuts::goToStart() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->goToStartFrame();
    } else if (impl_->controller_) {
        impl_->controller_->goToStartFrame();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_GOTO_START);
}

void ArtifactPlaybackShortcuts::goToEnd() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->goToEndFrame();
    } else if (impl_->controller_) {
        impl_->controller_->goToEndFrame();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_GOTO_END);
}

void ArtifactPlaybackShortcuts::shuttleForward() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->shuttleForward();
    } else if (impl_->controller_) {
        impl_->controller_->setPlaybackSpeed(std::max(1.0f, impl_->controller_->playbackSpeed() * 2.0f));
        impl_->controller_->play();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_SHUTTLE_FORWARD);
}

void ArtifactPlaybackShortcuts::shuttleReverse() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->shuttleReverse();
    } else if (impl_->controller_) {
        impl_->controller_->setPlaybackSpeed(-1.0f);
        impl_->controller_->play();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_SHUTTLE_REVERSE);
}

void ArtifactPlaybackShortcuts::shuttleStop() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->shuttleStop();
    } else if (impl_->controller_) {
        impl_->controller_->setPlaybackSpeed(0.0f);
        impl_->controller_->stop();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_SHUTTLE_STOP);
}

void ArtifactPlaybackShortcuts::nextFrame() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->goToNextFrame();
    } else if (impl_->controller_) {
        impl_->controller_->goToNextFrame();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_NEXT_FRAME);
}

void ArtifactPlaybackShortcuts::previousFrame() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->goToPreviousFrame();
    } else if (impl_->controller_) {
        impl_->controller_->goToPreviousFrame();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_PREV_FRAME);
}

void ArtifactPlaybackShortcuts::goToFrame(int frame) {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->goToFrame(FramePosition(frame));
    } else if (impl_->controller_) {
        impl_->controller_->goToFrame(FramePosition(frame));
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_GOTO_FRAME);
}

// ==================== In/Out Point Actions ====================

void ArtifactPlaybackShortcuts::setInPoint() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->setInPointAtCurrentFrame();
    } else if (impl_->inOutPoints_) {
        auto frame = impl_->controller_ ? impl_->controller_->currentFrame() : FramePosition(0);
        impl_->inOutPoints_->setInPoint(frame);
    }
    // InOutPoints publishes its own internal update event.
    publishPlaybackShortcutExecuted(Impl::ACTION_SET_IN_POINT);
}

void ArtifactPlaybackShortcuts::setOutPoint() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->setOutPointAtCurrentFrame();
    } else if (impl_->inOutPoints_) {
        auto frame = impl_->controller_ ? impl_->controller_->currentFrame() : FramePosition(0);
        impl_->inOutPoints_->setOutPoint(frame);
    }
    // InOutPoints publishes its own internal update event.
    publishPlaybackShortcutExecuted(Impl::ACTION_SET_OUT_POINT);
}

void ArtifactPlaybackShortcuts::clearInPoint() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->clearInPoint();
    } else if (impl_->inOutPoints_) {
        impl_->inOutPoints_->clearInPoint();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_CLEAR_IN_POINT);
}

void ArtifactPlaybackShortcuts::clearOutPoint() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->clearOutPoint();
    } else if (impl_->inOutPoints_) {
        impl_->inOutPoints_->clearOutPoint();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_CLEAR_OUT_POINT);
}

void ArtifactPlaybackShortcuts::clearInOutPoints() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->clearInOutPoints();
    } else if (impl_->inOutPoints_) {
        impl_->inOutPoints_->clearAllPoints();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_CLEAR_IN_OUT);
}

void ArtifactPlaybackShortcuts::goToInPoint() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->goToInPoint();
    } else if (impl_->inOutPoints_) {
        auto inPoint = impl_->inOutPoints_->inPoint();
        if (inPoint && impl_->controller_) {
            impl_->controller_->goToFrame(*inPoint);
        }
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_GOTO_IN_POINT);
}

void ArtifactPlaybackShortcuts::goToOutPoint() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->goToOutPoint();
    } else if (impl_->inOutPoints_) {
        auto outPoint = impl_->inOutPoints_->outPoint();
        if (outPoint && impl_->controller_) {
            impl_->controller_->goToFrame(*outPoint);
        }
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_GOTO_OUT_POINT);
}

void ArtifactPlaybackShortcuts::moveWorkAreaToCurrentFrame() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->moveWorkAreaToCurrentFrame();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_MOVE_WORK_AREA);
}

// ==================== Marker Actions ====================

void ArtifactPlaybackShortcuts::addMarker(const QString& comment) {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->addMarkerAtCurrentFrame(comment);
    } else if (impl_->inOutPoints_) {
        auto frame = impl_->controller_ ? impl_->controller_->currentFrame() : FramePosition(0);
        const QJsonObject before = impl_->inOutPoints_->toJson();
        impl_->inOutPoints_->addMarker(frame, comment, MarkerType::Comment);
        const QJsonObject after = impl_->inOutPoints_->toJson();
        if (before != after) {
            auto* undo = UndoManager::instance();
            if (undo && !undo->push(
                    std::make_unique<InOutPointsSnapshotCommand>(
                        impl_->inOutPoints_, before, after))) {
                impl_->inOutPoints_->fromJson(before);
            }
        }
    }
    // Marker persistence is handled by the command path.
    publishPlaybackShortcutExecuted(Impl::ACTION_ADD_MARKER);
}

void ArtifactPlaybackShortcuts::addChapterMarker(const QString& name) {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->addChapterMarkerAtCurrentFrame(name);
    } else if (impl_->inOutPoints_) {
        auto frame = impl_->controller_ ? impl_->controller_->currentFrame() : FramePosition(0);
        const QJsonObject before = impl_->inOutPoints_->toJson();
        impl_->inOutPoints_->addMarker(frame, name, MarkerType::Chapter);
        const QJsonObject after = impl_->inOutPoints_->toJson();
        if (before != after) {
            auto* undo = UndoManager::instance();
            if (undo && !undo->push(
                    std::make_unique<InOutPointsSnapshotCommand>(
                        impl_->inOutPoints_, before, after))) {
                impl_->inOutPoints_->fromJson(before);
            }
        }
    }
    // Marker persistence is handled by the command path.
    publishPlaybackShortcutExecuted(Impl::ACTION_ADD_CHAPTER);
}

void ArtifactPlaybackShortcuts::goToNextMarker() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->goToNextMarker();
    } else if (impl_->controller_) {
        impl_->controller_->goToNextMarker();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_NEXT_MARKER);
}

void ArtifactPlaybackShortcuts::goToPreviousMarker() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->goToPreviousMarker();
    } else if (impl_->controller_) {
        impl_->controller_->goToPreviousMarker();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_PREV_MARKER);
}

void ArtifactPlaybackShortcuts::goToNextChapter() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->goToNextChapter();
    } else if (impl_->controller_) {
        impl_->controller_->goToNextChapter();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_NEXT_CHAPTER);
}

void ArtifactPlaybackShortcuts::goToPreviousChapter() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->goToPreviousChapter();
    } else if (impl_->controller_) {
        impl_->controller_->goToPreviousChapter();
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_PREV_CHAPTER);
}

void ArtifactPlaybackShortcuts::deleteMarkerAtCurrent() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->deleteMarkerAtCurrentFrame();
    } else if (impl_->inOutPoints_) {
        auto frame = impl_->controller_ ? impl_->controller_->currentFrame() : FramePosition(0);
        const QJsonObject before = impl_->inOutPoints_->toJson();
        impl_->inOutPoints_->removeMarker(frame);
        const QJsonObject after = impl_->inOutPoints_->toJson();
        if (before != after) {
            auto* undo = UndoManager::instance();
            if (undo && !undo->push(
                    std::make_unique<InOutPointsSnapshotCommand>(
                        impl_->inOutPoints_, before, after))) {
                impl_->inOutPoints_->fromJson(before);
            }
        }
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_DELETE_MARKER);
}

void ArtifactPlaybackShortcuts::clearAllMarkers() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->clearAllMarkers();
    } else if (impl_->inOutPoints_) {
        const QJsonObject before = impl_->inOutPoints_->toJson();
        impl_->inOutPoints_->clearAllMarkers();
        const QJsonObject after = impl_->inOutPoints_->toJson();
        if (before != after) {
            auto* undo = UndoManager::instance();
            if (undo && !undo->push(
                    std::make_unique<InOutPointsSnapshotCommand>(
                        impl_->inOutPoints_, before, after))) {
                impl_->inOutPoints_->fromJson(before);
            }
        }
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_CLEAR_MARKERS);
}

// ==================== Speed Actions ====================

void ArtifactPlaybackShortcuts::setSpeedNormal() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->setPlaybackSpeed(1.0f);
    } else if (impl_->controller_) {
        impl_->controller_->setPlaybackSpeed(1.0f);
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_SPEED_NORMAL);
}

void ArtifactPlaybackShortcuts::setSpeedHalf() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->setPlaybackSpeed(0.5f);
    } else if (impl_->controller_) {
        impl_->controller_->setPlaybackSpeed(0.5f);
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_SPEED_HALF);
}

void ArtifactPlaybackShortcuts::setSpeedDouble() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->setPlaybackSpeed(2.0f);
    } else if (impl_->controller_) {
        impl_->controller_->setPlaybackSpeed(2.0f);
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_SPEED_DOUBLE);
}

void ArtifactPlaybackShortcuts::toggleLoop() {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->setLooping(!service->isLooping());
    } else if (impl_->controller_) {
        impl_->controller_->setLooping(!impl_->controller_->isLooping());
    }
    publishPlaybackShortcutExecuted(Impl::ACTION_TOGGLE_LOOP);
}

// ==================== Scrubbing ====================

void ArtifactPlaybackShortcuts::startScrub() {
    if (!impl_->controller_ && !ArtifactPlaybackService::instance()) return;
    // Pause and prepare for scrubbing
    if (auto* service = ArtifactPlaybackService::instance()) {
        if (service->isPlaying()) {
            service->pause();
        }
    } else if (impl_->controller_->isPlaying()) {
        impl_->controller_->pause();
    }
}

void ArtifactPlaybackShortcuts::scrubTo(int frame) {
    if (auto* service = ArtifactPlaybackService::instance()) {
        service->goToFrame(FramePosition(frame));
    } else if (impl_->controller_) {
        impl_->controller_->goToFrame(FramePosition(frame));
    }
}

void ArtifactPlaybackShortcuts::endScrub() {
    // Could start playing again if was playing before scrub
}

} // namespace Artifact
