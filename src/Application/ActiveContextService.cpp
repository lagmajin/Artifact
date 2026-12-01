module;
#include <utility>
#include <wobjectimpl.h>
#include <QMetaObject>

module Artifact.Service.ActiveContext;
import Artifact.Composition.Abstract;
import Artifact.Service.Playback;
import Frame.Position;

namespace Artifact
{

 class ArtifactActiveContextService::Impl
 {
 public:
  QObject* handler_ = nullptr;
  ArtifactCompositionPtr activeComp_ = nullptr;
 };

 W_OBJECT_IMPL(ArtifactActiveContextService)

 ArtifactActiveContextService::ArtifactActiveContextService(QObject* parent) 
  : QObject(parent), impl_(new Impl())
 {
 }

 ArtifactActiveContextService::~ArtifactActiveContextService() {
  delete impl_;
 }

 ArtifactActiveContextService* ArtifactActiveContextService::instance() {
  static ArtifactActiveContextService service;
  return &service;
 }

 void ArtifactActiveContextService::setHandler(QObject* obj) {
  impl_->handler_ = obj;
 }

 void ArtifactActiveContextService::setActiveComposition(ArtifactCompositionPtr comp) {
  if (impl_->activeComp_ == comp) return;
  impl_->activeComp_ = comp;
  if (auto* playback = ArtifactPlaybackService::instance()) {
   playback->setCurrentComposition(comp);
  }
}

 ArtifactCompositionPtr ArtifactActiveContextService::activeComposition() const {
  return impl_->activeComp_;
 }

 // --- Playback Actions ---
 void ArtifactActiveContextService::play() {
  if (impl_->handler_) QMetaObject::invokeMethod(impl_->handler_, "play");
  else if (auto* playback = ArtifactPlaybackService::instance()) playback->play();
  else if (impl_->activeComp_) impl_->activeComp_->play();
 }

 void ArtifactActiveContextService::pause() {
  if (impl_->handler_) QMetaObject::invokeMethod(impl_->handler_, "pause");
  else if (auto* playback = ArtifactPlaybackService::instance()) playback->pause();
  else if (impl_->activeComp_) impl_->activeComp_->pause();
 }

 void ArtifactActiveContextService::togglePlayPause() {
  if (impl_->handler_) QMetaObject::invokeMethod(impl_->handler_, "togglePlayPause");
  else if (auto* playback = ArtifactPlaybackService::instance()) playback->togglePlayPause();
  else if (impl_->activeComp_) impl_->activeComp_->togglePlayPause();
 }

 void ArtifactActiveContextService::stop() {
  if (impl_->handler_) QMetaObject::invokeMethod(impl_->handler_, "stop");
  else if (auto* playback = ArtifactPlaybackService::instance()) playback->stop();
  else if (impl_->activeComp_) impl_->activeComp_->stop();
 }

 void ArtifactActiveContextService::nextFrame() {
  if (impl_->handler_) QMetaObject::invokeMethod(impl_->handler_, "nextFrame");
  else if (auto* playback = ArtifactPlaybackService::instance()) playback->goToNextFrame();
  else if (impl_->activeComp_) impl_->activeComp_->goToFrame(impl_->activeComp_->framePosition().framePosition() + 1);
 }

 void ArtifactActiveContextService::prevFrame() {
  if (impl_->handler_) QMetaObject::invokeMethod(impl_->handler_, "prevFrame");
  else if (auto* playback = ArtifactPlaybackService::instance()) playback->goToPreviousFrame();
  else if (impl_->activeComp_) impl_->activeComp_->goToFrame(impl_->activeComp_->framePosition().framePosition() - 1);
 }

 void ArtifactActiveContextService::goToStart() {
  if (impl_->handler_) QMetaObject::invokeMethod(impl_->handler_, "goToStart");
  else if (auto* playback = ArtifactPlaybackService::instance()) playback->goToStartFrame();
  else if (impl_->activeComp_) impl_->activeComp_->goToStartFrame();
 }

 void ArtifactActiveContextService::goToEnd() {
  if (impl_->handler_) QMetaObject::invokeMethod(impl_->handler_, "goToEnd");
  else if (auto* playback = ArtifactPlaybackService::instance()) playback->goToEndFrame();
  else if (impl_->activeComp_) impl_->activeComp_->goToEndFrame();
 }

 void ArtifactActiveContextService::seekToFrame(qint64 frame) {
  if (impl_->handler_) QMetaObject::invokeMethod(impl_->handler_, "seekToFrame", Q_ARG(qint64, frame));
  else if (auto* playback = ArtifactPlaybackService::instance()) playback->goToFrame(FramePosition(static_cast<int>(frame)));
  else if (impl_->activeComp_) impl_->activeComp_->goToFrame(frame);
 }

};
