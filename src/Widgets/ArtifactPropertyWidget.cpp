module;

#include <QColor>
#include <QApplication>
#include <QCursor>
#include <QPoint>
#include <QPointer>
#include <QFont>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QFileDialog>
#include <QFocusEvent>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QIODevice>
#include <QJsonDocument>
#include <QJsonObject>
#include <QHBoxLayout>
#include <QMenu>
#include <QMessageBox>
#include <QInputDialog>
#include <QMetaObject>
#include <QMouseEvent>
#include <QThread>
#include <QDir>
#include <QMultiHash>
#include <QPalette>
#include <QPushButton>
#include <QToolButton>
#include <QStandardPaths>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <wobjectimpl.h>


#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <queue>
#include <random>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

module Artifact.Widgets.ArtifactPropertyWidget;

import Artifact.Layer.Abstract;
import Frame.Position;
import Artifact.Layer.MpmSand2D;
import Artifact.Layer.Text;
import Artifact.Layer.InitParams;
import Artifact.Composition.Abstract;
import Artifact.Widgets.PropertyEditor;
import Artifact.Widgets.PropertyPresentation;
import Property.Abstract;
import Memory.SharedPtr;
import Property.Group;
import Undo.UndoManager;
import Audio.Modulation.Modulator;
import Audio.Modulation.Router;
import Artifact.Effect.Abstract;
import Artifact.Application.Manager;
import Widgets.Utils.CSS;
import Artifact.Widgets.Timeline;
import Artifact.Widgets.LayerPanelWidget;
import Artifact.Widgets.ExpressionCopilotWidget;
import Artifact.Widgets.PropertyEditor;
import Artifact.Service.Playback;
import Artifact.Service.Project;
import Artifact.Service.Effect;
import Translation.Manager;
import Input.Operator;
import Event.Bus;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Playback.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Event.Undo.Types;
import Time.Rational;
import Script.Expression.Evaluator;
import Property.SerializationBridge;
import Settings.Accessibility;

namespace Artifact {

namespace detail {

using AbstractPropertyPtr = ArtifactCore::AbstractPropertyPtr;

constexpr int kPropertyRowLabelMinWidth = 132;
constexpr int kPropertyRowLabelMaxWidth = 184;
constexpr int kEffectRowLabelMaxWidth = 176;

bool samePropertyKeyframeSequence(
    const std::vector<ArtifactCore::KeyFrame> &lhs,
    const std::vector<ArtifactCore::KeyFrame> &rhs) {
  if (lhs.size() != rhs.size()) {
    return false;
  }
  for (size_t i = 0; i < lhs.size(); ++i) {
    const auto &a = lhs[i];
    const auto &b = rhs[i];
    if (a.time != b.time || a.value != b.value ||
        a.interpolation != b.interpolation || a.cp1_x != b.cp1_x ||
        a.cp1_y != b.cp1_y || a.cp2_x != b.cp2_x ||
        a.cp2_y != b.cp2_y || a.roving != b.roving ||
        a.anchor != b.anchor || a.colorLabel != b.colorLabel) {
      return false;
    }
  }
  return true;
}

void restorePropertyKeyframesWidget(
    const AbstractPropertyPtr &property,
    const std::vector<ArtifactCore::KeyFrame> &keyframes,
    const bool animatable) {
  if (!property) {
    return;
  }
  property->clearKeyFrames();
  for (const auto &keyframe : keyframes) {
    property->addKeyFrame(
        keyframe.time, keyframe.value, keyframe.interpolation,
        keyframe.cp1_x, keyframe.cp1_y, keyframe.cp2_x, keyframe.cp2_y,
        keyframe.roving);
    property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
    property->setKeyFrameColorLabelAt(keyframe.time, keyframe.colorLabel);
    property->setKeyFrameSoftAt(keyframe.time, keyframe.soft);
  }
  property->setAnimatable(animatable);
}

struct PropertyKeyframeRollback {
  ArtifactAbstractLayerPtr layer;
  AbstractPropertyPtr property;
  std::vector<ArtifactCore::KeyFrame> keyframes;
  bool animatable = false;
};

struct PropertyEditRollback {
  ArtifactAbstractLayerPtr layer;
  QString propertyName;
  AbstractPropertyPtr property;
  QVariant value;
  std::vector<ArtifactCore::KeyFrame> keyframes;
  bool animatable = false;
};

int propertyFrameRateScale(const ArtifactAbstractComposition *composition)
{
  if (!composition) {
    return 30;
  }
  const double rawFps = composition->frameRate().framerate();
  if (!std::isfinite(rawFps) || rawFps <= 0.0) {
    return 30;
  }
  return std::max(1, static_cast<int>(std::llround(
      std::clamp(rawFps, 1.0, 10000.0))));
}

struct LayerStateToggleDef {
  const char *propertyName;
  const char *label;
  const char *tooltip;
};

void applyPropertySearchPalette(QLineEdit *edit);
void applyPropertySectionLabel(QLabel *label, bool prominent);
void clearLayoutRecursive(QLayout *layout);
void updateScaleSupplementaryText(
    ArtifactPropertyEditorRowWidget *row,
    const ArtifactAbstractLayerPtr &layer,
    const AbstractPropertyPtr &property,
    const QVariant &value);
void launchExpressionCopilot(
    QWidget *parent, const QString &propertyName,
    const AbstractPropertyPtr &propertyPtr,
    const QString &initialExpression, const ArtifactAbstractLayerPtr &layer,
    const RationalTime &currentTime,
    const std::function<void(const QString &)> &applyHandler,
    ArtifactPropertyEditorRowWidget *inlineRow = nullptr);
void notifyLayerPropertyAnimationChanged(const ArtifactAbstractLayerPtr &layer);
void notifyLayerPropertyPreviewChanged(const ArtifactAbstractLayerPtr &layer);

void restoreLayerPropertySnapshot(
    const ArtifactAbstractLayerPtr &layer,
    const QString &propertyName,
    const AbstractPropertyPtr &property,
    const QVariant &value,
    const std::vector<ArtifactCore::KeyFrame> &keyframes,
    const bool animatable) {
  if (!layer || !property) {
    return;
  }
  layer->setLayerPropertyValue(propertyName, value);
  restorePropertyKeyframesWidget(property, keyframes, animatable);
  notifyLayerPropertyAnimationChanged(layer);
}

bool editEffectPropertyModulation(
    QWidget *parent, const ArtifactAbstractLayerPtr &layer,
    const ArtifactAbstractEffectPtr &effect, const QString &propertyName) {
  if (!parent || !layer || !effect || propertyName.isEmpty()) {
    return false;
  }
  QStringList sourceOptions{QStringLiteral("LFO"), QStringLiteral("Random"),
                            QStringLiteral("Macro")};
  bool accepted = false;
  const QString sourceType = QInputDialog::getItem(
      parent, QStringLiteral("Add Modulation"), QStringLiteral("Source"),
      sourceOptions, 0, false, &accepted);
  if (!accepted) {
    return false;
  }
  const double depth = QInputDialog::getDouble(
      parent, QStringLiteral("Add Modulation"), QStringLiteral("Depth"),
      1.0, -100.0, 100.0, 3, &accepted);
  if (!accepted) {
    return false;
  }
  const QString mode = QInputDialog::getItem(
      parent, QStringLiteral("Add Modulation"), QStringLiteral("Mix mode"),
      {QStringLiteral("Add"), QStringLiteral("Multiply")}, 0, false,
      &accepted);
  if (!accepted) {
    return false;
  }

  const auto before = effect->modulationRouter().snapshot();
  std::unique_ptr<ArtifactCore::Audio::Modulation::IModulatorSource> source;
  if (sourceType == QStringLiteral("Random")) {
    source = std::make_unique<ArtifactCore::Audio::Modulation::RandomSource>();
  } else if (sourceType == QStringLiteral("Macro")) {
    auto macro = std::make_unique<ArtifactCore::Audio::Modulation::MacroSource>();
    macro->setValue(0.5f);
    source = std::move(macro);
  } else {
    source = std::make_unique<ArtifactCore::Audio::Modulation::LfoSource>();
  }
  const auto sourceId = effect->modulationRouter().addSource(std::move(source));
  if (sourceId == 0) {
    effect->modulationRouter().restoreSnapshot(before);
    return false;
  }
  auto assignment = ArtifactCore::Audio::Modulation::ModulationAssignment::forPropertyPath(
      sourceId, effect->modulationPropertyPath(propertyName).toStdString(),
      static_cast<float>(depth),
      mode == QStringLiteral("Multiply")
          ? ArtifactCore::Audio::Modulation::ModulationMixMode::Multiply
          : ArtifactCore::Audio::Modulation::ModulationMixMode::Add);
  if (!effect->modulationRouter().addAssignment(assignment)) {
    effect->modulationRouter().restoreSnapshot(before);
    return false;
  }
  const auto after = effect->modulationRouter().snapshot();
  effect->modulationRouter().restoreSnapshot(before);
  const auto result = ArtifactEffectService::instance()->setEffectModulationSnapshot(
      layer->id(), effect->effectID().toQString(), after);
  return result.success;
}

constexpr std::array<LayerStateToggleDef, 8> kLayerStateToggleDefs = {{
    {"layer.visible", "Visible", "Show or hide the layer"},
    {"layer.locked", "Lock", "Prevent direct edits on the layer"},
    {"layer.selectionLocked", "Sel", "Prevent selection in the layer panel"},
    {"layer.transformLocked", "Xform", "Prevent transform edits"},
    {"layer.timingLocked", "Time", "Prevent timing edits"},
    {"layer.guide", "Guide", "Mark as guide layer"},
    {"layer.solo", "Solo", "Solo this layer"},
    {"layer.shy", "Shy", "Hide the layer from the panel"},
}};

struct EffectPresentationDescriptor {
  QString stageText;
  QString headingText;
  QString stageNoteText;
  LayerPresentationBadgeTone badgeTone = LayerPresentationBadgeTone::Neutral;
};

template <typename EffectPtr>
EffectPresentationDescriptor describeEffectPresentation(const EffectPtr &effect) {
  EffectPresentationDescriptor descriptor;
  descriptor.stageText = QStringLiteral("Effect");
  descriptor.headingText = QStringLiteral("Effect");
  descriptor.stageNoteText = QStringLiteral("Stage: Unknown");
  descriptor.badgeTone = LayerPresentationBadgeTone::Neutral;
  if (!effect) {
    return descriptor;
  }

  switch (effect->pipelineStage()) {
  case EffectPipelineStage::Generator:
    descriptor.stageText = QStringLiteral("Generator");
    descriptor.stageNoteText = QStringLiteral("Stage: Generator");
    descriptor.badgeTone = LayerPresentationBadgeTone::Motion;
    break;
  case EffectPipelineStage::GeometryTransform:
    descriptor.stageText = QStringLiteral("Geo Transform");
    descriptor.stageNoteText = QStringLiteral("Stage: Geometry Transform");
    descriptor.badgeTone = LayerPresentationBadgeTone::Motion;
    break;
  case EffectPipelineStage::MaterialRender:
    descriptor.stageText = QStringLiteral("Material");
    descriptor.stageNoteText = QStringLiteral("Stage: Material Render");
    descriptor.badgeTone = LayerPresentationBadgeTone::Media;
    break;
  case EffectPipelineStage::Rasterizer:
    descriptor.stageText = QStringLiteral("Rasterizer");
    descriptor.stageNoteText = QStringLiteral("Stage: Rasterizer");
    descriptor.badgeTone = LayerPresentationBadgeTone::Special;
    break;
  case EffectPipelineStage::LayerTransform:
    descriptor.stageText = QStringLiteral("Layer Transform");
    descriptor.stageNoteText = QStringLiteral("Stage: Layer Transform");
    descriptor.badgeTone = LayerPresentationBadgeTone::Container;
    break;
  default:
    break;
  }

  descriptor.headingText =
      QStringLiteral("%1 · %2")
          .arg(descriptor.stageText, effect->displayName().toQString());
  return descriptor;
}

class ScopedPropertyEditGuard final {
public:
  explicit ScopedPropertyEditGuard(int &depth) : depth_(depth) { ++depth_; }
  ~ScopedPropertyEditGuard() { --depth_; }

private:
  int &depth_;
};

class CollapsibleSectionButton final : public QToolButton {
public:
  explicit CollapsibleSectionButton(QWidget *parent = nullptr)
      : QToolButton(parent) {
    setCheckable(true);
    setAutoRaise(true);
    setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  }

  void setTarget(QWidget *target) {
    target_ = target;
    applyState(isChecked());
  }

protected:
  void mouseReleaseEvent(QMouseEvent *event) override {
    if (event) {
      event->accept();
    }
    toggle();
    applyState(isChecked());
  }

private:
  void applyState(bool expanded) {
    setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
    if (target_) {
      target_->setVisible(expanded);
    }
  }

  QPointer<QWidget> target_;
 };

 QStringList loadFavoriteProperties();
void saveFavoriteProperties(const QStringList &favorites);
bool isFavorite(const QString &propertyPath);
void toggleFavorite(const QString &propertyPath);
bool isExpandedInspectorSection(const QString &groupName);
bool shouldHideInspectorPropertyGroup(const QString &groupName);
bool isClonerSection(const QString &groupName);
bool isSourceReframeSection(const QString &groupName);

std::vector<AbstractPropertyPtr>
applyFavoriteFilter(
    const std::vector<AbstractPropertyPtr>
        &properties,
    bool favoriteOnly);
std::vector<AbstractPropertyPtr>
filteredGroupProperties(
    const ArtifactAbstractLayerPtr &layer, const QString &groupName,
    const std::vector<AbstractPropertyPtr>
        &properties);
std::vector<AbstractPropertyPtr>
inspectorProperties(
    const std::vector<AbstractPropertyPtr>
        &properties);
void registerCurrentLayerPropertySnapshot(
    const ArtifactAbstractLayerPtr &layer, const QString &focusedEffectId);
void alignPropertyRowLabels(
    const std::vector<ArtifactPropertyEditorRowWidget *> &rows, int minWidth,
    int maxWidth);
void addRowsFromProperties(
    QWidget *owner, QVBoxLayout *layout,
    const std::vector<AbstractPropertyPtr>
        &properties,
    const QString &filterText,
    const std::function<void(const QString &, const QVariant &)> &commitValue,
    const std::function<void(const QString &, const QVariant &)> &previewValue,
    const std::function<RationalTime()> &currentTimeProvider,
    const std::function<void(const QString &)> &keyframeChanged,
    const ArtifactAbstractLayerPtr &layer, bool *addedAny = nullptr,
    const QString &registryScope = QString(),
    QMultiHash<QString, ArtifactPropertyEditorRowWidget *> *registry = nullptr,
    std::vector<ArtifactPropertyEditorRowWidget *> *collectedRows = nullptr,
    const std::function<void(ArtifactPropertyEditorRowWidget *,
                             const AbstractPropertyPtr &)>
        &decorateRow = {},
    const std::function<void(
        ArtifactPropertyEditorRowWidget *,
        const AbstractPropertyPtr &,
    const QVariant &)> &rowValueChanged = {},
    const std::function<void(
        const QString &, const AbstractPropertyPtr &, const QVariant &)> &beginValueEdit = {},
    const std::function<void(const QString &)> &cancelValueEdit = {},
    const QStringList &mutationLayerIds = {});

} // namespace detail

using namespace detail;


W_OBJECT_IMPL(ArtifactPropertyWidget)

class ArtifactPropertyWidget::Impl {
public:
  ArtifactPropertyWidget *owner = nullptr;
  QWidget *containerWidget = nullptr;
  QVBoxLayout *mainLayout = nullptr;
  ArtifactAbstractLayerPtr currentLayer;
  std::vector<ArtifactAbstractEffectPtr> compositionEffects;
  QSet<ArtifactAbstractLayerPtr> targetLayers;
  QTimer *rebuildTimer = nullptr;
  QTimer *updateValuesTimer = nullptr;
  int rebuildDebounceMs = 80;
  int updateValuesDebounceMs = 0;
  QString filterText;
  QString focusedEffectId;
  bool rebuilding = false;
  // Rebuild requests can arrive while a dynamic property editor is being
  // torn down and recreated.  Keep a monotonic context revision so that the
  // final UI always represents the most recent layer/effect/filter state.
  quint64 rebuildRevision = 0;
  bool needsRebuildWhenVisible = false;
  bool valueColumnFirst = false;
  bool sliderBeforeValue = false;
  bool favoriteOnly = false;
  bool isPlaying = false;
  int mpmStatusFrameSampleCount = 0;
  enum class MpmGridStatusKind { Hidden, GridLimit, Backlog };
  int localPropertyEditDepth = 0;
  ArtifactAbstractLayerPtr pendingEffectPreviewLayer;
  bool effectPreviewPending = false;
  quint64 effectPreviewRevision = 0;
  QMultiHash<QString, ArtifactPropertyEditorRowWidget *> propertyEditors;
  QPointer<QLabel> mpmGridStatusLabel;
  MpmGridStatusKind mpmGridStatusKind = MpmGridStatusKind::Hidden;
  QSet<QString> channelLockedPaths;
  QSet<QString> selectedChannelPaths;
  QString rebuildSignature;
  QString pendingScrollGroupName;
  qint64 lastPropertyUpdateFramePosition = std::numeric_limits<qint64>::min();
  int64_t lastPropertyUpdateFps = -1;
  ArtifactCore::EventBus eventBus_ = ArtifactCore::globalEventBus();
  std::vector<ArtifactCore::EventBus::Subscription> eventBusSubscriptions_;

  void scheduleRebuild(int delayMs = -1) {
    ++rebuildRevision;
    if (!rebuildTimer) {
      return;
    }
    if (updateValuesTimer) {
      updateValuesTimer->stop();
    }
    const int delay = (delayMs < 0) ? rebuildDebounceMs : delayMs;
    rebuildTimer->start(std::max(0, delay));
  }

  void scheduleUpdateValues() {
    if (!updateValuesTimer || rebuilding) {
      return;
    }
    // If a full rebuild is already scheduled, don't bother with partial update
    if (rebuildTimer && rebuildTimer->isActive()) {
      return;
    }
    invalidatePropertyValueCache();
    updateValuesTimer->start(updateValuesDebounceMs);
  }

  void refreshMpmGridStatus() {
    if (!mpmGridStatusLabel) {
      return;
    }
    const auto mpmLayer = targetLayers.size() == 1
        ? ArtifactCore::dynamicPointerCast<ArtifactMpmSand2DLayer>(currentLayer)
        : ArtifactCore::SharedPtr<ArtifactMpmSand2DLayer>{};
    if (!mpmLayer) {
      mpmGridStatusKind = MpmGridStatusKind::Hidden;
      mpmGridStatusLabel->setVisible(false);
      return;
    }
    if (mpmLayer->isGridExpansionLimitReached()) {
      if (mpmGridStatusKind != MpmGridStatusKind::GridLimit) {
        mpmGridStatusLabel->setText(TranslationManager::instance().tr(
            QStringLiteral("menu.layer.mpm_sand.grid_limit_warning"),
            QStringLiteral("The sand simulation reached its grid limit. "
                           "Particle motion is being constrained.")));
      }
      mpmGridStatusKind = MpmGridStatusKind::GridLimit;
      mpmGridStatusLabel->setVisible(true);
      return;
    }
    constexpr float kBacklogWarningSeconds = 0.25f;
    const float backlogSeconds = mpmLayer->simulationBacklogSeconds();
    const bool isBehind = std::isfinite(backlogSeconds) &&
                          backlogSeconds >= kBacklogWarningSeconds;
    if (isBehind && mpmGridStatusKind != MpmGridStatusKind::Backlog) {
      mpmGridStatusLabel->setText(TranslationManager::instance().tr(
          QStringLiteral("menu.layer.mpm_sand.backlog_warning"),
          QStringLiteral("The sand simulation is falling behind. "
                         "Time may be skipped if the backlog reaches its limit.")));
    }
    mpmGridStatusKind = isBehind ? MpmGridStatusKind::Backlog
                                 : MpmGridStatusKind::Hidden;
    mpmGridStatusLabel->setVisible(isBehind);
  }

  void scheduleEffectPreview(const ArtifactAbstractLayerPtr &layer) {
    if (!layer || !owner) {
      return;
    }

    pendingEffectPreviewLayer = layer;
    if (effectPreviewPending) {
      return;
    }

    effectPreviewPending = true;
    const quint64 revision = ++effectPreviewRevision;
    // Color effects can still cross the GPU/CPU boundary in the fallback
    // renderer. Coalesce slider motion to a responsive preview cadence while
    // preserving the immediate, authoritative commit callback below.
    QTimer::singleShot(33, owner, [this, revision]() {
      if (revision != effectPreviewRevision) {
        return;
      }

      effectPreviewPending = false;
      const auto layer = pendingEffectPreviewLayer;
      pendingEffectPreviewLayer.reset();
      notifyLayerPropertyPreviewChanged(layer);
    });
  }

  void commitEffectPreview(const ArtifactAbstractLayerPtr &layer) {
    ++effectPreviewRevision;
    effectPreviewPending = false;
    pendingEffectPreviewLayer.reset();
    notifyLayerPropertyAnimationChanged(layer);
  }

  QString computeRebuildSignature() const;
  void invalidatePropertyValueCache();
  void rebuildUI();
  void scrollToGroupByName(const QString &groupName);
  void updatePropertyValues();
  void applyLockState();
  ArtifactPropertyEditorRowWidget* activeExpressionRow() const;
  AbstractPropertyPtr resolveRowProperty(
      const ArtifactPropertyEditorRowWidget *row) const;
  void openExpressionCopilotForProperty(
      const QString& propertyName,
      const AbstractPropertyPtr& propertyPtr,
      const QString& initialExpression,
      const RationalTime& currentTime);
};

void ArtifactPropertyWidget::focusInEvent(QFocusEvent* event) {
  if (auto* input = ArtifactCore::InputOperator::instance()) {
    input->setActiveContext(QStringLiteral("Panel.Properties"));
  }
  QScrollArea::focusInEvent(event);
}

void ArtifactPropertyWidget::focusOutEvent(QFocusEvent* event) {
  const QWidget *nextFocus = QApplication::focusWidget();
  const bool focusRemainsInPropertyPanel =
      nextFocus && (nextFocus == this || isAncestorOf(nextFocus));
  if (auto* input = ArtifactCore::InputOperator::instance()) {
    if (!focusRemainsInPropertyPanel &&
        input->activeContext() == QStringLiteral("Panel.Properties")) {
      input->setActiveContext(QStringLiteral("Global"));
    }
  }
  QScrollArea::focusOutEvent(event);
}

void ArtifactPropertyWidget::showEvent(QShowEvent *event) {
  QScrollArea::showEvent(event);
  if (impl_->needsRebuildWhenVisible) {
    impl_->needsRebuildWhenVisible = false;
    QTimer::singleShot(0, this, [this]() {
      if (impl_) {
        impl_->rebuildUI();
      }
    });
  } else {
    impl_->updatePropertyValues();
  }
}

AbstractPropertyPtr
ArtifactPropertyWidget::Impl::resolveRowProperty(
    const ArtifactPropertyEditorRowWidget *row) const {
  if (!row || !currentLayer) {
    return {};
  }

  const QString propertyName = row->propertyName();
  const QString propertyScope = row->property("propertyScope").toString();
  if (auto propertyPtr = currentLayer->getProperty(propertyName)) {
    return propertyPtr;
  }

  const auto effects = currentLayer->getEffects();
  for (const auto &effect : effects) {
    if (!effect) {
      continue;
    }
    if (!focusedEffectId.isEmpty() &&
        effect->effectID().toQString() != focusedEffectId) {
      continue;
    }

    const QString effectName = effect->displayName().toQString();
    for (const auto &property : effect->editableProperties()) {
      if (!property || property->getName().compare(
                           propertyName, Qt::CaseInsensitive) != 0) {
        continue;
      }
      if (!propertyScope.isEmpty() &&
          effectName.compare(propertyScope, Qt::CaseInsensitive) != 0 &&
          QStringLiteral("%1/%2").arg(effectName, propertyName)
              .compare(propertyScope, Qt::CaseInsensitive) != 0) {
        continue;
      }
      return property;
    }
  }

  return {};
}

QString ArtifactPropertyWidget::Impl::computeRebuildSignature() const {
  QString signature;
  signature.reserve(2048);

  signature += QStringLiteral("layers:");
  {
    QStringList ids;
    for (const auto &tl : targetLayers) {
      if (tl) { ids.push_back(tl->id().toString()); }
    }
    ids.sort();
    signature += ids.join(QLatin1Char(','));
  }
  signature += QLatin1Char('\n');

  signature += QStringLiteral("layer:");
  signature +=
      currentLayer ? currentLayer->id().toString() : QStringLiteral("<none>");
  signature += QLatin1Char('\n');

  signature += QStringLiteral("filter:");
  signature += filterText.trimmed();
  signature += QLatin1Char('\n');

  signature += QStringLiteral("focused:");
  signature += focusedEffectId.trimmed();
  signature += QLatin1Char('\n');

  signature += QStringLiteral("composition_effects:");
  signature += QString::number(compositionEffects.size());
  signature += QLatin1Char('\n');
  for (const auto &effect : compositionEffects) {
    if (!effect) {
      continue;
    }
    signature += QStringLiteral("composition_effect:");
    signature += effect->effectID().toQString();
    signature += QLatin1Char('|');
    signature += effect->displayName().toQString();
    signature += QLatin1Char('|');
    signature += QString::number(static_cast<int>(effect->pipelineStage()));
    signature += QLatin1Char('\n');
    for (const auto &property : effect->getProperties()) {
      signature += QStringLiteral("composition_effect_property:");
      signature += property.getName();
      signature += QLatin1Char('\n');
    }
  }

  signature += QStringLiteral("valueColumnFirst:");
  signature += valueColumnFirst ? QStringLiteral("1") : QStringLiteral("0");
  signature += QLatin1Char('\n');

  signature += QStringLiteral("sliderBeforeValue:");
  signature += sliderBeforeValue ? QStringLiteral("1") : QStringLiteral("0");
  signature += QLatin1Char('\n');

  signature += QStringLiteral("favoriteOnly:");
  signature += favoriteOnly ? QStringLiteral("1") : QStringLiteral("0");
  signature += QLatin1Char('\n');

  if (!currentLayer) {
    return signature;
  }

  const auto focused = focusedEffectId.trimmed();

  const auto layerGroups = currentLayer->getLayerPropertyGroups();
  for (const auto &groupDef : layerGroups) {
    signature += QStringLiteral("group:");
    signature += groupDef.name();
    signature += QLatin1Char('\n');

    const auto sortedProps = groupDef.sortedProperties();
    signature += QStringLiteral("group_count:");
    signature += QString::number(sortedProps.size());
    signature += QLatin1Char('\n');
    for (const auto &property : sortedProps) {
      if (!property) {
        continue;
      }
      signature += QStringLiteral("property:");
      signature += property->getName();
      signature += QLatin1Char('\n');
      if (property->getName().compare(QStringLiteral("solid.fillType"),
                                      Qt::CaseInsensitive) == 0) {
        signature += QStringLiteral("structural_value:");
        signature += property->getValue().toString();
        signature += QLatin1Char('\n');
      }
      if (property->getName().compare(QStringLiteral("sourceCrop.enabled"),
                                      Qt::CaseInsensitive) == 0) {
        signature += QStringLiteral("structural_value:");
        signature += property->getValue().toBool() ? QStringLiteral("1")
                                                   : QStringLiteral("0");
        signature += QLatin1Char('\n');
      }
    }
  }

  const auto effects = currentLayer->getEffects();
  for (const auto &effect : effects) {
    if (!effect) {
      continue;
    }
    if (!focused.isEmpty() && effect->effectID().toQString() != focused) {
      continue;
    }

    signature += QStringLiteral("effect:");
    signature += effect->effectID().toQString();
    signature += QLatin1Char('\n');

    signature += QStringLiteral("effect_name:");
    signature += effect->displayName().toQString();
    signature += QLatin1Char('\n');

    signature += QStringLiteral("effect_stage:");
    signature += QString::number(static_cast<int>(effect->pipelineStage()));
    signature += QLatin1Char('\n');

    ArtifactCore::PropertyGroup propGroup(effect->displayName().toQString());
    for (const auto &property : effect->getProperties()) {
      propGroup.addProperty(
          ArtifactCore::makeShared<ArtifactCore::AbstractProperty>(property));
    }

    const auto effectSummary =
        prioritizedSummaryProperties(propGroup.sortedProperties(), {}, 3);
    signature += QStringLiteral("effect_summary_count:");
    signature += QString::number(effectSummary.size());
    signature += QLatin1Char('\n');
    for (const auto &property : effectSummary) {
      if (!property) {
        continue;
      }
      signature += QStringLiteral("effect_summary_property:");
      signature += property->getName();
      signature += QLatin1Char('\n');
    }
  }

  return signature;
}

ArtifactPropertyWidget::ArtifactPropertyWidget(QWidget *parent)
    : QScrollArea(parent), impl_(new Impl()) {
  impl_->owner = this;
  ArtifactPropertyEditorRowWidget::setGlobalLayoutMode(
      impl_->valueColumnFirst ? ArtifactPropertyRowLayoutMode::EditorThenLabel
                              : ArtifactPropertyRowLayoutMode::LabelThenEditor);
  setGlobalNumericEditorLayoutMode(
      impl_->sliderBeforeValue
          ? ArtifactNumericEditorLayoutMode::SliderThenValue
          : ArtifactNumericEditorLayoutMode::ValueThenSlider);
  setObjectName(QStringLiteral("artifactPropertyWidget"));
  setFocusPolicy(Qt::StrongFocus);
  setAccessibleName(QStringLiteral("Property Editor"));
  setAccessibleDescription(QStringLiteral("Edit properties for the selected layer or effect"));
  setMinimumWidth(360);
  setWidgetResizable(true);
  setFrameShape(QFrame::NoFrame);
  applyPropertyPanelPalette(this);
  setContextMenuPolicy(Qt::CustomContextMenu);
  impl_->containerWidget = new QWidget(this);
  impl_->containerWidget->setObjectName(
      QStringLiteral("artifactPropertyContainer"));
  applyPropertyPanelPalette(impl_->containerWidget);
  impl_->mainLayout = new QVBoxLayout(impl_->containerWidget);
  impl_->mainLayout->setAlignment(Qt::AlignTop);
  // Keep the Property Editor dense enough that the current layer's primary
  // controls appear above the fold in a standard dock width.
  impl_->mainLayout->setContentsMargins(6, 6, 6, 8);
  impl_->mainLayout->setSpacing(4);

  setWidget(impl_->containerWidget);
  if (viewport()) {
    applyPropertyPanelPalette(viewport());
  }
  impl_->rebuildTimer = new QTimer(this);
  impl_->rebuildTimer->setSingleShot(true);
  QObject::connect(impl_->rebuildTimer, &QTimer::timeout, this,
                   [this]() { impl_->rebuildUI(); });

  impl_->updateValuesTimer = new QTimer(this);
  impl_->updateValuesTimer->setSingleShot(true);
  QObject::connect(impl_->updateValuesTimer, &QTimer::timeout, this,
                   [this]() { impl_->updatePropertyValues(); });
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<UndoManagerChangedEvent>(
          [this](const UndoManagerChangedEvent& event) {
            if (event.kind != UndoManagerChangeKind::HistoryChanged) return;
            const auto refresh = [this]() {
              if (impl_) impl_->scheduleUpdateValues();
            };
            if (QThread::currentThread() == thread()) {
              refresh();
            } else {
              QMetaObject::invokeMethod(this, refresh, Qt::QueuedConnection);
            }
          }));

  QObject::connect(this, &QWidget::customContextMenuRequested, this,
                   [this](const QPoint &pos) {
                     QMenu menu(this);
                     QAction *sliderBeforeValueAct =
                         menu.addAction(QStringLiteral("Slider before value"));
                     sliderBeforeValueAct->setCheckable(true);
                     sliderBeforeValueAct->setChecked(impl_->sliderBeforeValue);
                     QObject::connect(sliderBeforeValueAct, &QAction::toggled,
                                      this, [this](bool checked) {
                                        setSliderBeforeValue(checked);
                                      });
                     const QPoint origin = mapToGlobal(pos);
                     int menuX = origin.x();
                     int menuY = origin.y();
                     Accessibility::adjustContextMenuPosition(
                         menuX, menuY, menu.sizeHint().width());
                     menu.exec(QPoint(menuX, menuY));
                   });
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<PlaybackStateChangedEvent>(
          [this](const PlaybackStateChangedEvent &event) {
            impl_->isPlaying = event.state == PlaybackState::Playing;
            if (!impl_->isPlaying) {
              impl_->mpmStatusFrameSampleCount = 0;
              impl_->updatePropertyValues();
            }
          }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<FrameChangedEvent>(
          [this](const FrameChangedEvent &) {
            if (isVisible()) {
              // [Optimization] If playing, only update if it's the first frame
              // of playback or not playing.
              // High-frequency UI updates during playback can cause
              // significant lag.
              if (impl_->isPlaying) {
                if (++impl_->mpmStatusFrameSampleCount >= 8) {
                  impl_->mpmStatusFrameSampleCount = 0;
                  impl_->refreshMpmGridStatus();
                }
              } else {
                // Timeline scrubbing may publish many frame changes in one
                // gesture. Preserve immediate local property edits, but
                // coalesce evaluated-value refreshes to roughly one UI frame.
                impl_->invalidatePropertyValueCache();
                if (impl_->updateValuesTimer && !impl_->rebuilding) {
                  impl_->updateValuesTimer->start(16);
                }
              }
            } else {
              impl_->needsRebuildWhenVisible = true;
            }
          }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<ProjectChangedEvent>([this](const ProjectChangedEvent&) {
        if (impl_->currentLayer) {
          impl_->scheduleRebuild();
        }
      }));
  impl_->eventBusSubscriptions_.push_back(
      impl_->eventBus_.subscribe<LayerChangedEvent>(
          [this](const LayerChangedEvent &event) {
            if (event.changeType == LayerChangedEvent::ChangeType::FrameReady) return;
            const auto refresh = [this, layerId = event.layerId]() {
              if (!impl_ || impl_->localPropertyEditDepth > 0 ||
                  !impl_->currentLayer ||
                  impl_->currentLayer->id().toString() != layerId) {
                return;
              }
              impl_->scheduleUpdateValues();
            };
            if (QThread::currentThread() == thread()) {
              refresh();
            } else {
              QMetaObject::invokeMethod(this, refresh, Qt::QueuedConnection);
            }
          }));
}

ArtifactPropertyWidget::~ArtifactPropertyWidget() {
  delete impl_;
}

void ArtifactPropertyWidget::Impl::invalidatePropertyValueCache() {
  lastPropertyUpdateFramePosition = std::numeric_limits<qint64>::min();
  lastPropertyUpdateFps = -1;
}

QSize ArtifactPropertyWidget::sizeHint() const { return QSize(300, 600); }

void ArtifactPropertyWidget::setLayer(ArtifactAbstractLayerPtr layer) {
  if (impl_->currentLayer == layer && impl_->targetLayers.size() <= 1 &&
      impl_->compositionEffects.empty()) {
    // Same layer object can still need a full rebuild when visibility or groups change.
    impl_->invalidatePropertyValueCache();
    impl_->scheduleRebuild(0);
    return;
  }

  impl_->currentLayer = layer;
  impl_->compositionEffects.clear();
  impl_->targetLayers.clear();
  if (layer) {
    impl_->targetLayers.insert(layer);
  }
  impl_->invalidatePropertyValueCache();

  impl_->scheduleRebuild(0);
}

void ArtifactPropertyWidget::setCompositionEffects(
    const std::vector<ArtifactAbstractEffectPtr>& effects) {
  impl_->currentLayer = nullptr;
  impl_->targetLayers.clear();
  impl_->compositionEffects = effects;
  impl_->invalidatePropertyValueCache();
  impl_->scheduleRebuild(0);
}

void ArtifactPropertyWidget::setLayers(const QSet<ArtifactAbstractLayerPtr>& layers) {
  if (layers.isEmpty()) {
    clear();
    return;
  }

  // Use first layer as the primary for display
  auto primary = *layers.begin();
  impl_->currentLayer = primary;
  impl_->compositionEffects.clear();
  impl_->targetLayers = layers;
  impl_->invalidatePropertyValueCache();

  impl_->scheduleRebuild(0);
}

int ArtifactPropertyWidget::targetLayersCount() const {
  return static_cast<int>(impl_->targetLayers.size());
}

void ArtifactPropertyWidget::setFocusedEffectId(const QString &effectId) {
  const QString normalizedEffectId = effectId.trimmed();
  if (impl_->focusedEffectId == normalizedEffectId)
    return;
  impl_->focusedEffectId = normalizedEffectId;
  impl_->pendingScrollGroupName.clear();
  if (!normalizedEffectId.isEmpty()) {
    const auto matchesFocusedEffect = [&normalizedEffectId](
        const ArtifactAbstractEffectPtr &effect) {
      return effect &&
             effect->effectID().toQString() == normalizedEffectId;
    };
    for (const auto &effect : impl_->compositionEffects) {
      if (matchesFocusedEffect(effect)) {
        impl_->pendingScrollGroupName = effect->displayName().toQString();
        break;
      }
    }
    if (impl_->pendingScrollGroupName.isEmpty() && impl_->currentLayer) {
      for (const auto &effect : impl_->currentLayer->getEffects()) {
        if (matchesFocusedEffect(effect)) {
          impl_->pendingScrollGroupName = effect->displayName().toQString();
          break;
        }
      }
    }
  }
  // Effect selection is an explicit context switch. Deferring it through the
  // general 80 ms debounce makes effect insertion and rack selection feel
  // sluggish even when no rendering work is involved.
  impl_->scheduleRebuild(0);
}

void ArtifactPropertyWidget::clear() {
  impl_->currentLayer = nullptr;
  impl_->compositionEffects.clear();
  impl_->targetLayers.clear();
  impl_->focusedEffectId.clear();
  impl_->invalidatePropertyValueCache();
  impl_->scheduleRebuild(0);
}

void ArtifactPropertyWidget::setFilterText(const QString &text) {
  if (impl_->filterText == text)
    return;
  impl_->filterText = text;
  updateProperties();
}

QString ArtifactPropertyWidget::filterText() const { return impl_->filterText; }

void ArtifactPropertyWidget::setValueColumnFirst(const bool enabled) {
  if (impl_->valueColumnFirst == enabled) {
    return;
  }
  impl_->valueColumnFirst = enabled;
  ArtifactPropertyEditorRowWidget::setGlobalLayoutMode(
      enabled ? ArtifactPropertyRowLayoutMode::EditorThenLabel
              : ArtifactPropertyRowLayoutMode::LabelThenEditor);
  updateProperties();
}

bool ArtifactPropertyWidget::valueColumnFirst() const {
  return impl_->valueColumnFirst;
}

void ArtifactPropertyWidget::setSliderBeforeValue(const bool enabled) {
  if (impl_->sliderBeforeValue == enabled) {
    return;
  }
  impl_->sliderBeforeValue = enabled;
  setGlobalNumericEditorLayoutMode(
      enabled ? ArtifactNumericEditorLayoutMode::SliderThenValue
              : ArtifactNumericEditorLayoutMode::ValueThenSlider);
  updateProperties();
}

bool ArtifactPropertyWidget::sliderBeforeValue() const {
  return impl_->sliderBeforeValue;
}

void ArtifactPropertyWidget::setFavoriteOnly(const bool enabled) {
  if (impl_->favoriteOnly == enabled)
    return;
  impl_->favoriteOnly = enabled;
  updateProperties();
}

bool ArtifactPropertyWidget::favoriteOnly() const {
  return impl_->favoriteOnly;
}

void ArtifactPropertyWidget::updateProperties() { impl_->scheduleRebuild(80); }

bool ArtifactPropertyWidget::openActiveExpressionCopilot() {
  if (!impl_) {
    return false;
  }

  auto *row = impl_->activeExpressionRow();
  if (!row || !impl_->currentLayer) {
    return false;
  }

  const QString propertyName = row->propertyName();
  const QString propertyScope = row->property("propertyScope").toString();
  auto propertyPtr = impl_->resolveRowProperty(row);
  if (!propertyPtr) {
    return false;
  }

  const QString initialExpression = propertyPtr->hasExpression()
      ? propertyPtr->getExpression()
      : (row->editor() ? row->editor()->value().toString() : QString{});
  const auto playback = ArtifactPlaybackService::instance();
  const RationalTime currentTime =
      currentPlaybackTime(playback, impl_->currentLayer);
  impl_->openExpressionCopilotForProperty(propertyName, propertyPtr,
                                          initialExpression, currentTime);
  return true;
}

bool ArtifactPropertyWidget::clearActiveExpression() {
  if (!impl_) {
    return false;
  }

  auto *row = impl_->activeExpressionRow();
  if (!row || !impl_->currentLayer) {
    return false;
  }

  const QString propertyName = row->propertyName();
  const QString propertyScope = row->property("propertyScope").toString();
  auto propertyPtr = impl_->resolveRowProperty(row);
  if (!propertyPtr) {
    return false;
  }

  const QString beforeExpression = propertyPtr->getExpression();
  if (beforeExpression.isEmpty()) {
    return false;
  }
  const bool isLayerProperty =
      impl_->currentLayer->getProperty(propertyName) == propertyPtr;
  if (isLayerProperty) {
    if (auto *mgr = UndoManager::instance()) {
      if (!mgr->push(std::make_unique<SetLayerPropertyExpressionCommand>(
              impl_->currentLayer, propertyName, beforeExpression, QString{},
              QStringLiteral("Clear Expression")))) {
        return false;
      }
    } else {
      propertyPtr->setExpression(QString{});
    }
  } else {
    propertyPtr->setExpression(QString{});
  }
  if (impl_->currentLayer) {
    notifyLayerPropertyAnimationChanged(impl_->currentLayer);
  }
  impl_->scheduleRebuild(0);
  impl_->scheduleUpdateValues();
  return true;
}

bool ArtifactPropertyWidget::convertActiveExpressionToKeyframes() {
  if (!impl_) {
    return false;
  }

  auto *row = impl_->activeExpressionRow();
  if (!row || !impl_->currentLayer) {
    return false;
  }

  const QString propertyName = row->propertyName();
  const QString propertyScope = row->property("propertyScope").toString();
  auto propertyPtr = impl_->resolveRowProperty(row);
  if (!propertyPtr || !propertyPtr->hasExpression()) {
    return false;
  }

  auto *composition =
      static_cast<ArtifactAbstractComposition *>(impl_->currentLayer->composition());
  const int fps = propertyFrameRateScale(composition);
  int64_t startFrame = impl_->currentLayer->inPoint().framePosition();
  int64_t endFrame = impl_->currentLayer->outPoint().framePosition();
  if (endFrame <= startFrame) {
    endFrame = startFrame + 1;
  }

  ArtifactCore::ExpressionEvaluator evaluator;
  std::vector<std::pair<RationalTime, QVariant>> sampledKeyframes;
  sampledKeyframes.reserve(static_cast<size_t>(endFrame - startFrame));
  for (int64_t frame = startFrame; frame < endFrame; ++frame) {
    const RationalTime time(frame, fps);
    const QVariant sampledValue = propertyPtr->evaluateValue(time, &evaluator);
    sampledKeyframes.emplace_back(time, sampledValue);
  }

  if (sampledKeyframes.empty()) {
    return false;
  }

  const QString beforeExpression = propertyPtr->getExpression();
  const auto beforeKeyframes = propertyPtr->getKeyFrames();
  const bool beforeAnimatable = propertyPtr->isAnimatable();
  const bool isLayerProperty =
      impl_->currentLayer->getProperty(propertyName) == propertyPtr;
  propertyPtr->clearKeyFrames();
  propertyPtr->setExpression(QString{});
  for (const auto &[time, value] : sampledKeyframes) {
    propertyPtr->addKeyFrame(time, value);
  }

  if (isLayerProperty) {
    if (auto *mgr = UndoManager::instance()) {
      const auto afterKeyframes = propertyPtr->getKeyFrames();
      const bool afterAnimatable = propertyPtr->isAnimatable();
      auto macro = std::make_unique<MacroUndoCommand>(
          QStringLiteral("Convert Expression to Keyframes"));
      if (!samePropertyKeyframeSequence(beforeKeyframes, afterKeyframes)) {
        macro->addChild(std::make_unique<SetLayerPropertyKeyframesCommand>(
            impl_->currentLayer, propertyName, beforeKeyframes,
            afterKeyframes, QStringLiteral("Convert Keyframes"),
            beforeAnimatable, afterAnimatable));
      }
      if (beforeExpression != propertyPtr->getExpression()) {
        macro->addChild(std::make_unique<SetLayerPropertyExpressionCommand>(
            impl_->currentLayer, propertyName, beforeExpression,
            propertyPtr->getExpression(), QStringLiteral("Clear Expression")));
      }
      if (!mgr->push(std::move(macro))) {
        restorePropertyKeyframesWidget(propertyPtr, beforeKeyframes, beforeAnimatable);
        propertyPtr->setExpression(beforeExpression);
        notifyLayerPropertyAnimationChanged(impl_->currentLayer);
        return false;
      }
    }
  }

  if (impl_->currentLayer) {
    notifyLayerPropertyAnimationChanged(impl_->currentLayer);
  }
  impl_->scheduleRebuild(0);
  impl_->scheduleUpdateValues();
  return true;
}

bool ArtifactPropertyWidget::bakeActivePropertyToKeyframes() {
  if (!impl_) {
    return false;
  }

  auto *row = impl_->activeExpressionRow();
  if (!row || !impl_->currentLayer) {
    return false;
  }

  auto propertyPtr = impl_->resolveRowProperty(row);
  if (!propertyPtr || !propertyPtr->isAnimatable()) {
    return false;
  }

  auto *composition =
      static_cast<ArtifactAbstractComposition *>(impl_->currentLayer->composition());
  const int fps = propertyFrameRateScale(composition);
  int64_t startFrame = impl_->currentLayer->inPoint().framePosition();
  int64_t endFrame = impl_->currentLayer->outPoint().framePosition();
  if (composition) {
    startFrame = std::max<int64_t>(startFrame, composition->frameRange().start());
    endFrame = std::min<int64_t>(endFrame, composition->frameRange().end());
  }
  if (endFrame <= startFrame) {
    endFrame = startFrame + 1;
  }

  const auto previousFrame = composition ? composition->framePosition() : FramePosition(startFrame);
  std::vector<std::pair<RationalTime, QVariant>> sampledKeyframes;
  sampledKeyframes.reserve(static_cast<size_t>(endFrame - startFrame));

  for (int64_t frame = startFrame; frame < endFrame; ++frame) {
    const RationalTime time(frame, fps);
    if (composition) {
      composition->goToFrame(frame);
    } else {
      impl_->currentLayer->goToFrame(frame);
    }
    const QVariant sampledValue = propertyPtr->getValue();
    sampledKeyframes.emplace_back(time, sampledValue);
  }

  if (composition) {
    composition->goToFrame(previousFrame.framePosition());
  } else {
    impl_->currentLayer->goToFrame(previousFrame.framePosition());
  }

  if (sampledKeyframes.empty()) {
    return false;
  }

  const auto beforeKeyframes = propertyPtr->getKeyFrames();
  const bool beforeAnimatable = propertyPtr->isAnimatable();
  const bool isLayerProperty =
      impl_->currentLayer->getProperty(row->propertyName()) == propertyPtr;
  propertyPtr->clearKeyFrames();
  for (const auto &[time, value] : sampledKeyframes) {
    propertyPtr->addKeyFrame(time, value);
  }

  if (!samePropertyKeyframeSequence(beforeKeyframes,
                                    propertyPtr->getKeyFrames())) {
    if (isLayerProperty) {
      if (auto *mgr = UndoManager::instance()) {
        const auto afterKeyframes = propertyPtr->getKeyFrames();
        const bool afterAnimatable = propertyPtr->isAnimatable();
        if (!mgr->push(std::make_unique<SetLayerPropertyKeyframesCommand>(
                impl_->currentLayer, row->propertyName(), beforeKeyframes,
                afterKeyframes, QStringLiteral("Bake Property to Keyframes"),
                beforeAnimatable, afterAnimatable))) {
          restorePropertyKeyframesWidget(propertyPtr, beforeKeyframes, beforeAnimatable);
          notifyLayerPropertyAnimationChanged(impl_->currentLayer);
          return false;
        }
      }
    }
  }

  if (impl_->currentLayer) {
    notifyLayerPropertyAnimationChanged(impl_->currentLayer);
  }
  impl_->scheduleRebuild(0);
  impl_->scheduleUpdateValues();
  return true;
}

bool ArtifactPropertyWidget::saveActiveExpressionPreset() {
  if (!impl_) {
    return false;
  }

  auto *row = impl_->activeExpressionRow();
  if (!row || !impl_->currentLayer) {
    return false;
  }

  const QString propertyName = row->propertyName();
  const QString propertyScope = row->property("propertyScope").toString();
  auto propertyPtr = impl_->resolveRowProperty(row);
  if (!propertyPtr) {
    return false;
  }

  const QString defaultDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
      + QStringLiteral("/presets");
  QDir().mkpath(defaultDir);
  const QString filePath = QFileDialog::getSaveFileName(
      this,
      QStringLiteral("Save Animation Preset"),
      defaultDir,
      QStringLiteral("Animation Preset (*.json)"));
  if (filePath.isEmpty()) {
    return false;
  }

  QJsonObject root;
  root[QStringLiteral("kind")] = QStringLiteral("artifact.animation.property");
  root[QStringLiteral("propertyName")] = propertyName;
  if (!propertyScope.isEmpty()) {
    root[QStringLiteral("propertyScope")] = propertyScope;
  }
  root[QStringLiteral("layerId")] = impl_->currentLayer->id().toString();
  root[QStringLiteral("focusedEffectId")] = impl_->focusedEffectId;

  const auto serialized = ArtifactCore::PropertySerializationBridge::serializeProperty(propertyPtr);
  QJsonObject propertyObj;
  propertyObj[QStringLiteral("name")] = serialized.name;
  propertyObj[QStringLiteral("type")] = serialized.type;
  propertyObj[QStringLiteral("value")] = serialized.value;
  if (!serialized.expression.isEmpty()) {
    propertyObj[QStringLiteral("expression")] = serialized.expression;
  }
  if (!serialized.keyframes.isEmpty()) {
    propertyObj[QStringLiteral("keyframes")] = serialized.keyframes;
  }
  if (!serialized.metadata.isEmpty()) {
    propertyObj[QStringLiteral("metadata")] = serialized.metadata;
  }
  root[QStringLiteral("property")] = propertyObj;

  QFile file(filePath);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    return false;
  }
  file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
  return true;
}

bool ArtifactPropertyWidget::loadActiveExpressionPreset() {
  if (!impl_) {
    return false;
  }

  auto *row = impl_->activeExpressionRow();
  if (!row || !impl_->currentLayer) {
    return false;
  }

  const QString propertyName = row->propertyName();
  const QString propertyScope = row->property("propertyScope").toString();
  auto propertyPtr = impl_->resolveRowProperty(row);
  if (!propertyPtr) {
    return false;
  }

  const QString defaultDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
      + QStringLiteral("/presets");
  const QString filePath = QFileDialog::getOpenFileName(
      this,
      QStringLiteral("Load Animation Preset"),
      defaultDir,
      QStringLiteral("Animation Preset (*.json)"));
  if (filePath.isEmpty()) {
    return false;
  }

  QFile file(filePath);
  constexpr qint64 kMaxAnimationPresetBytes = 16LL * 1024LL * 1024LL;
  if (file.size() <= 0 || file.size() > kMaxAnimationPresetBytes ||
      !file.open(QIODevice::ReadOnly)) {
    return false;
  }
  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
  if (!doc.isObject()) {
    return false;
  }
  const QJsonObject root = doc.object();
  const QString savedScope = root.value(QStringLiteral("propertyScope")).toString();
  if (!savedScope.isEmpty() &&
      (propertyScope.isEmpty() ||
       savedScope.compare(propertyScope, Qt::CaseInsensitive) != 0)) {
    return false;
  }
  const QJsonObject propertyObj = root.value(QStringLiteral("property")).toObject();
  if (propertyObj.isEmpty()) {
    return false;
  }

  ArtifactCore::SerializedProperty serialized;
  serialized.name = propertyObj.value(QStringLiteral("name")).toString();
  serialized.type = propertyObj.value(QStringLiteral("type")).toInt();
  serialized.value = propertyObj.value(QStringLiteral("value"));
  serialized.expression = propertyObj.value(QStringLiteral("expression"))
                              .toString().trimmed().left(16384);
  serialized.keyframes = propertyObj.value(QStringLiteral("keyframes")).toArray();
  serialized.metadata = propertyObj.value(QStringLiteral("metadata")).toObject();

  ArtifactCore::PropertySerializationBridge::deserializeProperty(propertyPtr, serialized);
  if (impl_->currentLayer) {
    notifyLayerPropertyAnimationChanged(impl_->currentLayer);
  }
  impl_->scheduleRebuild(0);
  impl_->scheduleUpdateValues();
  return true;
}

bool ArtifactPropertyWidget::hasActiveExpressionTarget() const {
  if (!impl_) {
    return false;
  }
  return impl_->activeExpressionRow() != nullptr;
}

QString ArtifactPropertyWidget::activePropertyPath() const {
  if (!impl_) {
    return {};
  }
  auto *row = impl_->activeExpressionRow();
  return row ? row->propertyName() : QString{};
}

Artifact::ArtifactAbstractLayerPtr ArtifactPropertyWidget::activePropertyLayer() const {
  if (!impl_) {
    return {};
  }
  return impl_->currentLayer;
}

void ArtifactPropertyWidget::Impl::updatePropertyValues() {
  if (!currentLayer)
    return;
  refreshMpmGridStatus();
  if (rebuilding) return;

  auto *playback = ArtifactPlaybackService::instance();
  const auto now = currentPlaybackTime(playback, currentLayer);
  const int64_t fps_val = std::max<int64_t>(1, now.scale());
  const qint64 framePosition = now.value();
  if (framePosition == lastPropertyUpdateFramePosition &&
      fps_val == lastPropertyUpdateFps) {
    applyLockState();
    return;
  }
  lastPropertyUpdateFramePosition = framePosition;
  lastPropertyUpdateFps = fps_val;

  for (auto it = propertyEditors.begin(); it != propertyEditors.end(); ++it) {
    auto *row = it.value();
    if (!row)
      continue;

    auto propertyPtr = resolveRowProperty(row);
    if (!propertyPtr)
      continue;

    auto *editor = row->editor();
    if (!editor)
      continue;

    // アニメーション値を計算して反映
    const QVariant animatedValue = propertyPtr->interpolateValue(now);
    if (animatedValue.isValid() && !editor->hasFocus()) {
      editor->setValueFromVariant(animatedValue);
    }

    updateScaleSupplementaryText(row, currentLayer, propertyPtr,
                                 animatedValue.isValid() ? animatedValue
                                                         : propertyPtr->getValue());

    const bool hasAnyKeyframes = propertyPtr->hasKeyFrames();
    row->setKeyframeChecked(propertyPtr->hasKeyFrameAt(now));
    row->setKeyframeAnchor(propertyPtr->getKeyFrameAnchorAt(now));
    row->setKeyframeModeEnabled(row->isKeyframeModeEnabled() ||
                                propertyPtr->hasKeyFrameAt(now));
    row->setNavigationEnabled(hasAnyKeyframes || propertyPtr->isAnimatable());
  }

  applyLockState();
}

void ArtifactPropertyWidget::Impl::applyLockState() {
  if (!currentLayer) {
    return;
  }

  const bool locked = currentLayer->isLocked();
  for (auto it = propertyEditors.begin(); it != propertyEditors.end(); ++it) {
    auto *row = it.value();
    if (!row) {
      continue;
    }
    const bool isLockRow = row->propertyName().compare(
                               QStringLiteral("layer.locked"),
                               Qt::CaseInsensitive) == 0;
    row->setEnabled(!locked || isLockRow);
  }
}

ArtifactPropertyEditorRowWidget* ArtifactPropertyWidget::Impl::activeExpressionRow() const {
  if (!currentLayer) {
    return nullptr;
  }

  QWidget* focus = QApplication::focusWidget();
  for (auto it = propertyEditors.begin(); it != propertyEditors.end(); ++it) {
    auto* row = it.value();
    if (!row || !row->isVisible()) {
      continue;
    }
    auto property = resolveRowProperty(row);
    if (!property || !property->isAnimatable()) {
      continue;
    }
    if (focus && (row == focus || row->isAncestorOf(focus))) {
      return row;
    }
    if (row->hasFocus()) {
      return row;
    }
    if (row->editor() && row->editor()->hasFocus()) {
      return row;
    }
  }
  return nullptr;
}

void ArtifactPropertyWidget::Impl::openExpressionCopilotForProperty(
    const QString& propertyName,
    const AbstractPropertyPtr& propertyPtr,
    const QString& initialExpression,
    const RationalTime& currentTime) {
  if (!propertyPtr) {
    return;
  }

  launchExpressionCopilot(
      owner,
      propertyName,
      propertyPtr,
      initialExpression,
      currentLayer,
      currentTime,
      [this, propertyPtr, propertyName](const QString &expression) {
        const QString beforeExpression = propertyPtr->getExpression();
        if (beforeExpression == expression) {
          return;
        }
        const bool isLayerProperty =
            currentLayer && currentLayer->getProperty(propertyName) == propertyPtr;
        if (isLayerProperty) {
          if (auto *mgr = UndoManager::instance()) {
            if (!mgr->push(std::make_unique<SetLayerPropertyExpressionCommand>(
                    currentLayer, propertyName, beforeExpression, expression,
                    QStringLiteral("Edit Expression")))) {
              return;
            }
          } else {
            propertyPtr->setExpression(expression);
          }
        } else {
          propertyPtr->setExpression(expression);
        }
        if (currentLayer) {
          notifyLayerPropertyAnimationChanged(currentLayer);
        }
        scheduleRebuild(0);
        scheduleUpdateValues();
      });
}

void ArtifactPropertyWidget::Impl::rebuildUI() {
  if (rebuilding)
    return;

  // 1. 可視性チェック: 非表示なら後回しにする
  if (!owner->isVisible()) {
    needsRebuildWhenVisible = true;
    return;
  }

  rebuilding = true;
  const quint64 rebuildingRevision = rebuildRevision;
  const auto finishRebuild = [this, rebuildingRevision]() {
    rebuilding = false;
    // A setter/event changed the editing context while rows were being
    // rebuilt.  Do one follow-up pass for that newest context instead of
    // leaving the previous tab's rows on screen.
    if (rebuildRevision != rebuildingRevision) {
      scheduleRebuild(0);
    }
  };

  const QString nextSignature = computeRebuildSignature();
  if (nextSignature == rebuildSignature) {
    finishRebuild();
    updatePropertyValues();
    if (!pendingScrollGroupName.isEmpty()) {
      QTimer::singleShot(0, owner, [this]() { scrollToGroupByName(pendingScrollGroupName); });
      pendingScrollGroupName.clear();
    }
    return;
  }
  rebuildSignature = nextSignature;
  invalidatePropertyValueCache();

  clearLayoutRecursive(mainLayout);
  mpmGridStatusLabel = nullptr;
  mpmGridStatusKind = MpmGridStatusKind::Hidden;
  propertyEditors.clear();
  const bool embeddedComponentEditor =
      owner && owner->property("artifactEmbeddedComponentEditor").toBool();

  if (!currentLayer && compositionEffects.empty()) {
    QLabel *emptyLabel = new QLabel("Select a layer or composition effect to edit properties");
    emptyLabel->setObjectName(QStringLiteral("propertyEmptyLabel"));
    emptyLabel->setAlignment(Qt::AlignCenter);
    applyPropertySectionLabel(emptyLabel, true);
    mainLayout->addWidget(emptyLabel);
    finishRebuild();
    return;
  }

  if (currentLayer && !embeddedComponentEditor) {
    const QString layerName = currentLayer->layerName().trimmed();
    const QString selectionText = targetLayers.size() > 1
        ? QStringLiteral("%1 Layers Selected").arg(targetLayers.size())
        : (layerName.isEmpty() ? QStringLiteral("Layer Properties") : layerName);
    auto *selectionHeader = new QLabel(
        selectionText);
    selectionHeader->setObjectName(QStringLiteral("propertySelectionHeader"));
    selectionHeader->setMinimumHeight(32);
    selectionHeader->setContentsMargins(8, 2, 8, 2);
    QFont headerFont = selectionHeader->font();
    headerFont.setPointSize(12);
    headerFont.setWeight(QFont::DemiBold);
    selectionHeader->setFont(headerFont);
    applyPropertySectionLabel(selectionHeader, true);
    mainLayout->addWidget(selectionHeader);
    if (const auto mpmLayer =
            ArtifactCore::dynamicPointerCast<ArtifactMpmSand2DLayer>(
                currentLayer);
        mpmLayer && targetLayers.size() == 1) {
      auto *statusLabel = new QLabel(
          TranslationManager::instance().tr(
              QStringLiteral("menu.layer.mpm_sand.grid_limit_warning"),
              QStringLiteral("The sand simulation reached its grid limit. "
                             "Particle motion is being constrained.")));
      statusLabel->setObjectName(QStringLiteral("mpmGridExpansionWarning"));
      statusLabel->setWordWrap(true);
      statusLabel->setContentsMargins(8, 4, 8, 4);
      applyPropertySectionLabel(statusLabel, false);
      applyThemeTextPalette(statusLabel, 110);
      mpmGridStatusLabel = statusLabel;
      mainLayout->addWidget(statusLabel);
      refreshMpmGridStatus();
    }
  }

  if (!embeddedComponentEditor) {
    auto *searchEdit = new QLineEdit();
    searchEdit->setObjectName(QStringLiteral("propertyFilterEdit"));
    searchEdit->setPlaceholderText("Search properties...");
    searchEdit->setText(filterText);
    applyPropertySearchPalette(searchEdit);
    QObject::connect(searchEdit, &QLineEdit::textChanged,
                     [this](const QString &text) {
                       filterText = text;
                       scheduleRebuild(80);
                     });

    // Search and favorite filtering are one local browsing decision.
    auto *favRow = new QWidget();
    favRow->setObjectName(QStringLiteral("propertySearchRow"));
    auto *favLayout = new QHBoxLayout(favRow);
    favLayout->setContentsMargins(0, 0, 0, 0);
    favLayout->setSpacing(4);
    favLayout->addWidget(searchEdit, 1);
    auto *favToggle = new QPushButton(QStringLiteral("Favorites"));
    favToggle->setCheckable(true);
    favToggle->setChecked(favoriteOnly);
    favToggle->setObjectName(QStringLiteral("favoriteToggleButton"));
    favToggle->setFlat(true);
    favToggle->setCursor(Qt::PointingHandCursor);
    favToggle->setToolTip(QStringLiteral("Show only favorite properties"));
    favLayout->addWidget(favToggle, 0);
    QObject::connect(favToggle, &QPushButton::toggled, owner,
                     [this](bool checked) {
                       if (owner) {
                         owner->setFavoriteOnly(checked);
                       }
                     });
    mainLayout->addWidget(favRow);
  }

  if (currentLayer && !embeddedComponentEditor) {
    auto *stateRow = new QWidget();
    stateRow->setObjectName(QStringLiteral("layerStateToggleRow"));
    // Visibility/lock/timing state already belongs to the layer panel. Keep
    // the controls alive for compatibility, but do not spend Property Editor
    // vertical space on a duplicate toolbar.
    stateRow->setVisible(false);
    auto *stateLayout = new QHBoxLayout(stateRow);
    stateLayout->setContentsMargins(4, 2, 4, 2);
    stateLayout->setSpacing(4);

    for (const auto &toggleDef : kLayerStateToggleDefs) {
      const auto property = currentLayer->getProperty(QString::fromLatin1(toggleDef.propertyName));
      if (!property ||
          property->getType() != ArtifactCore::PropertyType::Boolean) {
        continue;
      }
      auto *button = new QToolButton(stateRow);
      button->setCheckable(true);
      button->setAutoRaise(true);
      button->setToolButtonStyle(Qt::ToolButtonTextOnly);
      button->setText(QString::fromLatin1(toggleDef.label));
      button->setToolTip(QString::fromLatin1(toggleDef.tooltip));
      button->setAccessibleName(button->text());
      button->setAccessibleDescription(button->toolTip());
      button->setObjectName(QStringLiteral("layerStateToggleButton"));
      button->setChecked(property->getValue().toBool());
      button->setCursor(Qt::PointingHandCursor);
      button->setMinimumWidth(Accessibility::scaledSize(56));
      stateLayout->addWidget(button);
      QObject::connect(button, &QToolButton::toggled, stateRow,
                       [this, propertyName = QString::fromLatin1(toggleDef.propertyName)](bool checked) {
                         if (!currentLayer) {
                           return;
                         }
                         for (const auto &layer : targetLayers) {
                           if (!layer) {
                             continue;
                           }
                           layer->setLayerPropertyValue(propertyName, checked);
                           notifyLayerPropertyAnimationChanged(layer);
                         }
                         scheduleRebuild(0);
                       });
    }
    stateLayout->addStretch();
    mainLayout->addWidget(stateRow);
  }

  if (!currentLayer) {
    bool hasAnyCompositionEffectProperties = false;
    const bool hasFocusedEffect = !focusedEffectId.trimmed().isEmpty();
    auto *playback = ArtifactPlaybackService::instance();
    const auto currentCompositionEffectTime = [playback]() {
      return currentPlaybackTime(playback);
    };

    if (hasFocusedEffect) {
      auto *focusedLabel = new QLabel(
          QStringLiteral("Focused Composition Effect ID: %1").arg(focusedEffectId));
      focusedLabel->setObjectName(QStringLiteral("propertySectionLabel"));
      applyPropertySectionLabel(focusedLabel, true);
      applyThemeTextPalette(focusedLabel, 110);
      mainLayout->addWidget(focusedLabel);
    }

    for (const auto &effect : compositionEffects) {
      if (!effect) {
        continue;
      }
      if (hasFocusedEffect && effect->effectID().toQString() != focusedEffectId) {
        continue;
      }

      const auto presentation = describeEffectPresentation(effect);
      QGroupBox *group = new QGroupBox(
          QStringLiteral("Composition / %1").arg(presentation.headingText));
      auto *groupLayout = new QVBoxLayout(group);
      groupLayout->setContentsMargins(10, 8, 10, 8);
      groupLayout->setSpacing(5);
      applyPropertySectionBox(group);
      applyThemeTextPalette(group, 120);

      auto *effectActions = new QWidget(group);
      auto *effectActionsLayout = new QHBoxLayout(effectActions);
      effectActionsLayout->setContentsMargins(0, 0, 0, 0);
      effectActionsLayout->setSpacing(4);
      auto *enabledButton = new QToolButton(effectActions);
      enabledButton->setCheckable(true);
      enabledButton->setAutoRaise(true);
      enabledButton->setText(QStringLiteral("Enabled"));
      enabledButton->setChecked(effect->isEnabled());
      enabledButton->setToolTip(QStringLiteral("Enable or disable this effect"));
      effectActionsLayout->addWidget(enabledButton);
      auto *removeButton = new QToolButton(effectActions);
      removeButton->setAutoRaise(true);
      removeButton->setText(QStringLiteral("Remove"));
      removeButton->setToolTip(QStringLiteral("Remove this effect (Undo available)"));
      effectActionsLayout->addWidget(removeButton);
      effectActionsLayout->addStretch();
      groupLayout->addWidget(effectActions);
      QObject::connect(enabledButton, &QToolButton::toggled, group,
                       [this, effect](bool enabled) {
                         auto *service = ArtifactEffectService::instance();
                         if (!service) {
                           return;
                         }
                         const auto result = service->setCompositionEffectEnabled(
                             effect->effectID().toQString(), enabled);
                         if (!result.success) {
                           effect->setEnabled(!enabled);
                           return;
                         }
                         scheduleRebuild(0);
                       });
      QObject::connect(removeButton, &QToolButton::clicked, group,
                       [this, effect, group](bool) {
                         const auto result = QMessageBox::question(
                             group, QStringLiteral("Remove Effect"),
                             QStringLiteral("Remove %1 from this composition?")
                                 .arg(effect->displayName().toQString()),
                             QMessageBox::Yes | QMessageBox::No,
                             QMessageBox::No);
                         if (result != QMessageBox::Yes) {
                           return;
                         }
                         auto *service = ArtifactEffectService::instance();
                         if (service && service->removeEffectFromCurrentComposition(
                                           effect->effectID().toQString())
                                           .success) {
                           focusedEffectId.clear();
                           scheduleRebuild(0);
                         }
                       });

      auto *stageLabel = new QLabel(presentation.stageNoteText, group);
      stageLabel->setObjectName(QStringLiteral("propertySectionNote"));
      stageLabel->setWordWrap(true);
      applyPresentationToneLabel(stageLabel, presentation.badgeTone, false);
      groupLayout->addWidget(stageLabel);

      ArtifactCore::PropertyGroup propGroup(effect->displayName().toQString());
      for (const auto &p : effect->editableProperties()) {
        if (p) {
          propGroup.addProperty(p);
        }
      }

      auto sortedProps = propGroup.sortedProperties();
      if (favoriteOnly) {
        const auto favs = loadFavoriteProperties();
        if (!favs.isEmpty()) {
          std::vector<AbstractPropertyPtr> favFiltered;
          favFiltered.reserve(sortedProps.size());
          for (const auto &p : sortedProps) {
            if (p && favs.contains(p->getName(), Qt::CaseInsensitive)) {
              favFiltered.push_back(p);
            }
          }
          sortedProps.swap(favFiltered);
        } else {
          sortedProps.clear();
        }
      }
      if (sortedProps.empty()) {
        delete group;
        continue;
      }

      bool addedGroupProperties = false;
      std::vector<ArtifactPropertyEditorRowWidget *> effectRows;
      addRowsFromProperties(
          group, groupLayout, sortedProps, filterText,
          [this, effect](const QString &name, const QVariant &value) {
            ScopedPropertyEditGuard guard(localPropertyEditDepth);
            if (name == QStringLiteral("Effect Region Enabled")) {
              if (value.toBool()) effect->setEffectRegion(effect->hasEffectRegion() ? effect->effectRegion() : QRectF(0, 0, 1, 1));
              else effect->clearEffectRegion();
            } else if (name.startsWith(QStringLiteral("Effect Region "))) {
              QRectF region = effect->hasEffectRegion() ? effect->effectRegion() : QRectF(0, 0, 1, 1);
              if (name.endsWith(QStringLiteral(" X"))) region.moveLeft(value.toDouble());
              else if (name.endsWith(QStringLiteral(" Y"))) region.moveTop(value.toDouble());
              else if (name.endsWith(QStringLiteral(" Width"))) region.setWidth(std::max(0.0, value.toDouble()));
              else if (name.endsWith(QStringLiteral(" Height"))) region.setHeight(std::max(0.0, value.toDouble()));
              effect->setEffectRegion(region);
            } else if (!effect->setCommonPropertyValue(name, value)) effect->setPropertyValue(name, value);
            scheduleUpdateValues();
          },
          [this, effect](const QString &name, const QVariant &value) {
            ScopedPropertyEditGuard guard(localPropertyEditDepth);
            if (name == QStringLiteral("Effect Region Enabled")) {
              if (value.toBool()) effect->setEffectRegion(effect->hasEffectRegion() ? effect->effectRegion() : QRectF(0, 0, 1, 1));
              else effect->clearEffectRegion();
            } else if (name.startsWith(QStringLiteral("Effect Region "))) {
              QRectF region = effect->hasEffectRegion() ? effect->effectRegion() : QRectF(0, 0, 1, 1);
              if (name.endsWith(QStringLiteral(" X"))) region.moveLeft(value.toDouble());
              else if (name.endsWith(QStringLiteral(" Y"))) region.moveTop(value.toDouble());
              else if (name.endsWith(QStringLiteral(" Width"))) region.setWidth(std::max(0.0, value.toDouble()));
              else if (name.endsWith(QStringLiteral(" Height"))) region.setHeight(std::max(0.0, value.toDouble()));
              effect->setEffectRegion(region);
            } else if (!effect->setCommonPropertyValue(name, value)) effect->setPropertyValue(name, value);
          },
          currentCompositionEffectTime,
          [this](const QString &) { scheduleUpdateValues(); },
          ArtifactAbstractLayerPtr{},
          &addedGroupProperties, presentation.headingText, &propertyEditors, &effectRows,
          {});

      if (addedGroupProperties) {
        alignPropertyRowLabels(effectRows, kPropertyRowLabelMinWidth,
                               kEffectRowLabelMaxWidth);
        mainLayout->addWidget(group);
        hasAnyCompositionEffectProperties = true;
      } else {
        delete group;
      }
    }

    if (!hasAnyCompositionEffectProperties) {
      QLabel *emptyProps = new QLabel("No editable composition effect properties");
      emptyProps->setAlignment(Qt::AlignCenter);
      applyPropertySectionLabel(emptyProps, true);
      mainLayout->addWidget(emptyProps);
    }

    mainLayout->addStretch();

    finishRebuild();
    return;
  }

  bool hasAnyProperties = false;

  const ArtifactAbstractLayerPtr layer = currentLayer;
  QStringList targetLayerMutationIds;
  targetLayerMutationIds.reserve(static_cast<qsizetype>(targetLayers.size()));
  for (const auto &target : targetLayers) {
    if (!target) continue;
    const QString id = target->id().toQString();
    if (!targetLayerMutationIds.contains(id)) targetLayerMutationIds.append(id);
  }
  auto *playback = ArtifactPlaybackService::instance();
  const auto currentLayerTime = [playback, layer]() {
    return currentPlaybackTime(playback, layer);
  };
  registerCurrentLayerPropertySnapshot(layer, focusedEffectId);

    const auto notifyLayerKeyframeChanged = [this, layer, currentLayerTime](
                                               const QString &propertyName) {
    if (!layer) {
      return;
    }

    // Property rows operate on the primary layer's property object. When
    // multiple layers are selected, mirror the current keyframe state to the
    // other compatible layers so keyframe toggles and auto-key edits remain
    // a true batch operation instead of only changing the visible primary.
      const auto sourceProperty = layer->getProperty(propertyName);
      const auto now = currentLayerTime();
      if (sourceProperty && targetLayers.size() > 1) {
        const auto sourceKeys = sourceProperty->getKeyFrames();
        const auto sourceKey = std::find_if(
          sourceKeys.cbegin(), sourceKeys.cend(),
          [&now](const auto &key) { return key.time == now; });
        auto macro = std::make_unique<MacroUndoCommand>(
            QStringLiteral("Mirror Keyframe to Selected Layers"));
        std::vector<PropertyKeyframeRollback> rollbacks;
        bool hasChanges = false;
        for (const auto &target : targetLayers) {
          if (!target || target == layer) {
            continue;
          }
          const auto targetProperty = target->getProperty(propertyName);
          if (!targetProperty) {
            continue;
          }
          const auto beforeKeyframes = targetProperty->getKeyFrames();
          const bool beforeAnimatable = targetProperty->isAnimatable();
          if (sourceKey != sourceKeys.cend()) {
            targetProperty->setAnimatable(true);
            targetProperty->addKeyFrame(now, sourceKey->value);
          } else {
            targetProperty->removeKeyFrame(now);
          }
          const bool afterAnimatable = targetProperty->isAnimatable();
          const auto afterKeyframes = targetProperty->getKeyFrames();
          const bool keyframesChanged = !samePropertyKeyframeSequence(
              beforeKeyframes, afterKeyframes);
          const bool animatableChanged = beforeAnimatable != afterAnimatable;
          if (keyframesChanged || animatableChanged) {
            rollbacks.push_back(PropertyKeyframeRollback{
                target, targetProperty, beforeKeyframes, beforeAnimatable});
            macro->addChild(std::make_unique<SetLayerPropertyKeyframesCommand>(
                target, propertyName, beforeKeyframes, afterKeyframes,
                QStringLiteral("Mirror Keyframe"), beforeAnimatable,
                afterAnimatable));
            hasChanges = true;
          }
          notifyLayerPropertyAnimationChanged(target);
        }
        if (hasChanges) {
          if (auto *mgr = UndoManager::instance()) {
            if (!mgr->push(std::move(macro))) {
              for (const auto &rollback : rollbacks) {
                restorePropertyKeyframesWidget(
                    rollback.property, rollback.keyframes, rollback.animatable);
                notifyLayerPropertyAnimationChanged(rollback.layer);
              }
            }
          }
        }
      }
    notifyLayerPropertyAnimationChanged(layer);
  };

  const auto layerGroups = layer ? layer->getLayerPropertyGroups()
                                 : std::vector<ArtifactCore::PropertyGroup>{};

  const auto decorateLayerRow =
      [this, layer](ArtifactPropertyEditorRowWidget *row,
                    const AbstractPropertyPtr &property) {
        if (!row || !property) {
          return;
        }
        updateScaleSupplementaryText(row, layer, property,
                                     property->getValue());
        const QString propName = property->getName();
        if (targetLayers.size() > 1) {
          const QVariant primaryValue = property->getValue();
          bool mixed = false;
          for (const auto &target : targetLayers) {
            if (!target || target == layer) {
              continue;
            }
            const auto targetProperty = target->getProperty(propName);
            if (!targetProperty || targetProperty->getValue() != primaryValue) {
              mixed = true;
              break;
            }
          }
          if (mixed) {
            row->setSupplementaryText(QStringLiteral("Mixed"));
            row->setEditorToolTip(QStringLiteral(
                "Selected layers have different values. Editing applies the new value to all compatible layers."));
          }
        }
        const bool fav = isFavorite(propName);
        row->setShowFavoriteButton(true);
        row->setShowResetButton(true);
        row->setFavoriteChecked(fav);
        row->setFavoriteHandler([this, propName](bool checked) {
          toggleFavorite(propName);
          if (favoriteOnly) {
            scheduleRebuild(0);
          }
        });
      };
  const auto updateLayerRowValue =
      [layer](ArtifactPropertyEditorRowWidget *row,
              const AbstractPropertyPtr &property,
              const QVariant &value) {
        updateScaleSupplementaryText(row, layer, property, value);
      };

  auto channelPropertyEditSnapshots =
      ArtifactCore::makeShared<QHash<QString, QHash<QString, QVariant>>>();
  auto channelPropertyKeyframeSnapshots =
      ArtifactCore::makeShared<
          QHash<QString, QHash<QString, std::vector<ArtifactCore::KeyFrame>>>>();
  auto channelPropertyAnimatableSnapshots =
      ArtifactCore::makeShared<QHash<QString, QHash<QString, bool>>>();
  const auto beginChannelValueEdit =
      [this, channelPropertyEditSnapshots, channelPropertyKeyframeSnapshots,
       channelPropertyAnimatableSnapshots](
          const QString &name, const AbstractPropertyPtr &, const QVariant &) {
        if (channelPropertyEditSnapshots->contains(name)) {
          return;
        }
        QHash<QString, QVariant> snapshot;
        QHash<QString, std::vector<ArtifactCore::KeyFrame>> keyframeSnapshot;
        QHash<QString, bool> animatableSnapshot;
        for (const auto &target : targetLayers) {
          if (!target) continue;
          if (const auto property = target->getProperty(name)) {
            snapshot.insert(target->id().toQString(), property->getValue());
            keyframeSnapshot.insert(target->id().toQString(),
                                    property->getKeyFrames());
            animatableSnapshot.insert(target->id().toQString(),
                                      property->isAnimatable());
          }
        }
        channelPropertyEditSnapshots->insert(name, std::move(snapshot));
        channelPropertyKeyframeSnapshots->insert(name,
                                                 std::move(keyframeSnapshot));
        channelPropertyAnimatableSnapshots->insert(name,
                                                   std::move(animatableSnapshot));
      };
  const auto cancelChannelValueEdit =
      [this, channelPropertyEditSnapshots, channelPropertyKeyframeSnapshots,
       channelPropertyAnimatableSnapshots](const QString &name) {
        const auto valueSnapshot = channelPropertyEditSnapshots->constFind(name);
        const auto keyframeSnapshot =
            channelPropertyKeyframeSnapshots->constFind(name);
        const auto animatableSnapshot =
            channelPropertyAnimatableSnapshots->constFind(name);
        for (const auto &target : targetLayers) {
          if (!target) continue;
          const QString id = target->id().toQString();
          const auto property = target->getProperty(name);
          if (!property || valueSnapshot == channelPropertyEditSnapshots->cend() ||
              keyframeSnapshot == channelPropertyKeyframeSnapshots->cend() ||
              animatableSnapshot == channelPropertyAnimatableSnapshots->cend() ||
              !valueSnapshot->contains(id) || !keyframeSnapshot->contains(id) ||
              !animatableSnapshot->contains(id)) continue;
          restoreLayerPropertySnapshot(
              target, name, property, valueSnapshot->value(id),
              keyframeSnapshot->value(id), animatableSnapshot->value(id));
        }
        channelPropertyEditSnapshots->remove(name);
        channelPropertyKeyframeSnapshots->remove(name);
        channelPropertyAnimatableSnapshots->remove(name);
      };
  const auto commitChannelValue =
      [this, channelPropertyEditSnapshots, channelPropertyKeyframeSnapshots,
       channelPropertyAnimatableSnapshots](
          const QString &name, const QVariant &value) {
        auto macro = std::make_unique<MacroUndoCommand>(
            QStringLiteral("Edit Channel Property"));
        std::vector<PropertyEditRollback> rollbacks;
        bool hasChanges = false;
        const auto snapshotIt = channelPropertyEditSnapshots->constFind(name);
        const auto keyframeSnapshotIt =
            channelPropertyKeyframeSnapshots->constFind(name);
        const auto animatableSnapshotIt =
            channelPropertyAnimatableSnapshots->constFind(name);
        for (const auto &target : targetLayers) {
          if (!target) continue;
          const auto property = target->getProperty(name);
          if (!property) continue;
          QVariant before = property->getValue();
          if (snapshotIt != channelPropertyEditSnapshots->cend()) {
            const auto beforeIt = snapshotIt->constFind(target->id().toQString());
            if (beforeIt != snapshotIt->cend()) {
              before = beforeIt.value();
            }
          }
          std::vector<ArtifactCore::KeyFrame> beforeKeyframes;
          if (keyframeSnapshotIt != channelPropertyKeyframeSnapshots->cend()) {
            const auto beforeKeyframeIt =
                keyframeSnapshotIt->constFind(target->id().toQString());
            if (beforeKeyframeIt != keyframeSnapshotIt->cend()) {
              beforeKeyframes = beforeKeyframeIt.value();
            }
          }
          bool beforeAnimatable = property->isAnimatable();
          if (animatableSnapshotIt != channelPropertyAnimatableSnapshots->cend()) {
            const auto beforeAnimatableIt =
                animatableSnapshotIt->constFind(target->id().toQString());
            if (beforeAnimatableIt != animatableSnapshotIt->cend()) {
              beforeAnimatable = beforeAnimatableIt.value();
            }
          }
          target->setLayerPropertyValue(name, value);
          const QVariant afterValue = property->getValue();
          const bool afterAnimatable = property->isAnimatable();
          const auto afterKeyframes = property->getKeyFrames();
          const bool keyframesChanged = !samePropertyKeyframeSequence(
              beforeKeyframes, afterKeyframes);
          const bool animatableChanged = beforeAnimatable != afterAnimatable;
          if (keyframesChanged || animatableChanged || before != afterValue) {
            rollbacks.push_back(PropertyEditRollback{
                target, name, property, before, beforeKeyframes,
                beforeAnimatable});
          }
          if (keyframesChanged || animatableChanged) {
            macro->addChild(std::make_unique<SetLayerPropertyKeyframesCommand>(
                target, name, beforeKeyframes, afterKeyframes,
                QStringLiteral("Edit Channel Property Keyframes"),
                beforeAnimatable, afterAnimatable));
            hasChanges = true;
          }
          if (before != afterValue) {
            macro->addChild(std::make_unique<SetLayerPropertyValueCommand>(
                target, name, before, afterValue));
            hasChanges = true;
          }
        }
        channelPropertyEditSnapshots->remove(name);
        channelPropertyKeyframeSnapshots->remove(name);
        channelPropertyAnimatableSnapshots->remove(name);
        if (hasChanges) {
          if (auto *mgr = UndoManager::instance();
              mgr && !mgr->push(std::move(macro))) {
            for (const auto &rollback : rollbacks) {
              restoreLayerPropertySnapshot(
                  rollback.layer, rollback.propertyName, rollback.property,
                  rollback.value, rollback.keyframes, rollback.animatable);
            }
          }
        }
      };
  const auto previewChannelValue =
      [this](const QString &name, const QVariant &value) {
        for (const auto &target : targetLayers) {
          if (target) target->setLayerPropertyValue(name, value);
        }
      };

  // Keep a compact Channel Box surface at the top of the Inspector.  It
  // reuses the normal property-editor rows so keying, Auto-Key, undo, and
  // scrub behavior stay on the established property path.
  if (focusedEffectId.trimmed().isEmpty()) {
    static const QStringList channelPaths{
        QStringLiteral("transform.position.x"),
        QStringLiteral("transform.position.y"),
        QStringLiteral("transform.rotation"),
        QStringLiteral("transform.scale.x"),
        QStringLiteral("transform.scale.y"),
        QStringLiteral("layer.opacity")};
    std::vector<AbstractPropertyPtr> channelProperties;
    for (const auto &path : channelPaths) {
      if (const auto property = layer->getProperty(path)) {
        channelProperties.push_back(property);
      }
    }
    if (!channelProperties.empty()) {
      auto *channelBox = new QGroupBox(QStringLiteral("Channel Box"),
                                       containerWidget);
      auto *channelLayout = new QVBoxLayout(channelBox);
      channelLayout->setContentsMargins(8, 6, 8, 6);
      channelLayout->setSpacing(2);
      applyPropertySectionBox(channelBox);
      const QString lockSettingsKey =
          QStringLiteral("UI/ChannelBox/Locked/") +
          layer->id().toString();
      const QString selectionSettingsKey =
          QStringLiteral("UI/ChannelBox/Selected/") + layer->id().toString();
      selectedChannelPaths.clear();
      for (const auto &path : QSettings().value(selectionSettingsKey).toStringList()) {
        if (channelPaths.contains(path)) selectedChannelPaths.insert(path);
      }
      QSet<QString> persistedLocks;
      for (const auto &path : QSettings().value(lockSettingsKey).toStringList()) {
        persistedLocks.insert(path);
      }
      for (const auto &path : persistedLocks) {
        if (channelPaths.contains(path)) {
          channelLockedPaths.insert(path);
        }
      }
      if (!selectedChannelPaths.isEmpty()) {
        if (const auto *host = channelBox->window()) {
          const auto timelines = host->findChildren<ArtifactTimelineWidget*>();
          for (auto *timeline : timelines) {
            if (timeline) timeline->setSelectedPropertyPaths(selectedChannelPaths);
          }
        }
      }
      auto *keyAllButton = new QPushButton(QStringLiteral("Key All"), channelBox);
      keyAllButton->setToolTip(QStringLiteral(
          "Insert keyframes for all visible Channel Box properties"));
      QObject::connect(keyAllButton, &QPushButton::clicked, channelBox,
                       [this, currentLayerTime]() {
                          auto macro = std::make_unique<MacroUndoCommand>(
                              QStringLiteral("Key All Channel Properties"));
                          std::vector<PropertyKeyframeRollback> rollbacks;
                          bool hasChanges = false;
                         for (const auto &target : targetLayers) {
                           if (!target) continue;
                           for (const auto &path : channelPaths) {
                             const auto property = target->getProperty(path);
                             if (!property) continue;
                             const auto beforeKeyframes = property->getKeyFrames();
                             const bool beforeAnimatable =
                                 property->isAnimatable();
                             property->setAnimatable(true);
                             property->addKeyFrame(currentLayerTime(),
                                                   property->getValue());
                             const bool afterAnimatable =
                                 property->isAnimatable();
                             const auto afterKeyframes = property->getKeyFrames();
                             const bool keyframesChanged =
                                 !samePropertyKeyframeSequence(beforeKeyframes,
                                                               afterKeyframes);
                              const bool animatableChanged =
                                  beforeAnimatable != afterAnimatable;
                              if (keyframesChanged || animatableChanged) {
                                rollbacks.push_back(PropertyKeyframeRollback{
                                    target, property, beforeKeyframes,
                                    beforeAnimatable});
                                macro->addChild(
                                   std::make_unique<SetLayerPropertyKeyframesCommand>(
                                       target, path, beforeKeyframes,
                                       afterKeyframes,
                                       QStringLiteral("Key Channel Property"),
                                       beforeAnimatable, afterAnimatable));
                               hasChanges = true;
                             }
                             notifyLayerPropertyAnimationChanged(target);
                           }
                          }
                          if (hasChanges) {
                            if (auto *mgr = UndoManager::instance();
                                mgr && !mgr->push(std::move(macro))) {
                              for (const auto &rollback : rollbacks) {
                                restorePropertyKeyframesWidget(
                                    rollback.property, rollback.keyframes,
                                    rollback.animatable);
                                notifyLayerPropertyAnimationChanged(
                                    rollback.layer);
                              }
                            }
                          }
                       });
      channelLayout->addWidget(keyAllButton);
      auto *lockButton = new QPushButton(QStringLiteral("Lock Channels"), channelBox);
      lockButton->setToolTip(QStringLiteral(
          "Lock or unlock all visible Channel Box properties"));
      const bool allChannelsLocked = std::all_of(
          channelPaths.cbegin(), channelPaths.cend(),
          [this](const QString &path) { return channelLockedPaths.contains(path); });
      lockButton->setText(allChannelsLocked ? QStringLiteral("Unlock Channels")
                                             : QStringLiteral("Lock Channels"));
      QObject::connect(lockButton, &QPushButton::clicked, channelBox,
                       [this, lockButton, lockSettingsKey]() {
                         const bool shouldUnlock = std::all_of(
                             channelPaths.cbegin(), channelPaths.cend(),
                             [this](const QString &path) {
                               return channelLockedPaths.contains(path);
                             });
                         if (shouldUnlock) {
                           for (const auto &path : channelPaths) {
                             channelLockedPaths.remove(path);
                           }
       } else {
                           for (const auto &path : channelPaths) {
                             channelLockedPaths.insert(path);
                           }
                         }
                         QStringList persisted;
                         for (const auto &path : channelLockedPaths) {
                           persisted.append(path);
                         }
                         QSettings().setValue(lockSettingsKey, persisted);
                         lockButton->setText(shouldUnlock
                                                 ? QStringLiteral("Lock Channels")
                                                 : QStringLiteral("Unlock Channels"));
                         scheduleRebuild(0);
                       });
      channelLayout->addWidget(lockButton);
      std::vector<ArtifactPropertyEditorRowWidget *> channelRows;
      addRowsFromProperties(
          channelBox, channelLayout, channelProperties, filterText,
          commitChannelValue, previewChannelValue, currentLayerTime,
          notifyLayerKeyframeChanged, layer, nullptr,
          QStringLiteral("channelBox"), &propertyEditors, &channelRows,
          decorateLayerRow, updateLayerRowValue, beginChannelValueEdit,
          cancelChannelValueEdit, targetLayerMutationIds);
      if (!channelRows.empty()) {
        alignPropertyRowLabels(channelRows, kPropertyRowLabelMinWidth,
                               kPropertyRowLabelMaxWidth);
        for (auto *row : channelRows) {
          if (row && channelLockedPaths.contains(row->propertyName())) {
            row->setEnabled(false);
            row->setToolTip(QStringLiteral("Channel is locked. Unlock it in Channel Box to edit."));
          }
          if (row) {
            const QString path = row->propertyName();
            row->setSelectionChecked(selectedChannelPaths.contains(path));
            row->setSelectionHandler(
                [this, channelBox, selectionSettingsKey, path](
                    Qt::KeyboardModifiers modifiers) {
                  if (modifiers.testFlag(Qt::ControlModifier)) {
                    if (selectedChannelPaths.contains(path))
                      selectedChannelPaths.remove(path);
                    else
                      selectedChannelPaths.insert(path);
                  } else {
                    selectedChannelPaths.clear();
                    selectedChannelPaths.insert(path);
                  }
                   for (auto *candidate : channelBox->findChildren<QWidget*>()) {
                     auto *row = dynamic_cast<ArtifactPropertyEditorRowWidget *>(candidate);
                     if (!row) {
                       continue;
                     }
                     row->setSelectionChecked(
                         selectedChannelPaths.contains(row->propertyName()));
                  }
                  QStringList persisted;
                  for (const auto &selected : selectedChannelPaths)
                    persisted.append(selected);
                  QSettings().setValue(selectionSettingsKey, persisted);
                  if (const auto *host = channelBox->window()) {
                    const auto timelines = host->findChildren<ArtifactTimelineWidget*>();
                    for (auto *timeline : timelines) {
                      if (timeline) timeline->setSelectedPropertyPaths(selectedChannelPaths);
                    }
                  }
                });
          }
        }
        auto *keySelectedButton =
            new QPushButton(QStringLiteral("Key Selected"), channelBox);
        keySelectedButton->setToolTip(QStringLiteral(
            "Insert a keyframe for the active Channel Box row"));
        QObject::connect(
            keySelectedButton, &QPushButton::clicked, channelBox,
            [this, layer, channelBox, channelRows, currentLayerTime,
             selectionSettingsKey]() {
              if (!layer) return;
              QWidget *focus = QApplication::focusWidget();
              ArtifactPropertyEditorRowWidget *selectedRow = nullptr;
              for (auto *row : channelRows) {
                if (row && (row->hasFocus() || (focus && row->isAncestorOf(focus)))) {
                  selectedRow = row;
                  break;
                }
              }
              if (!selectedRow) return;
              selectedChannelPaths.insert(selectedRow->propertyName());
               for (auto *candidate : channelBox->findChildren<QWidget*>()) {
                 auto *row = dynamic_cast<ArtifactPropertyEditorRowWidget *>(candidate);
                 if (!row) {
                   continue;
                 }
                 row->setSelectionChecked(
                     selectedChannelPaths.contains(row->propertyName()));
              }
              QStringList persistedSelection;
              for (const auto &path : selectedChannelPaths) persistedSelection.append(path);
              QSettings().setValue(selectionSettingsKey, persistedSelection);
              if (const auto *host = channelBox->window()) {
                const auto timelines = host->findChildren<ArtifactTimelineWidget*>();
                for (auto *timeline : timelines) {
                  if (timeline) timeline->setSelectedPropertyPaths(selectedChannelPaths);
                }
              }
              auto macro = std::make_unique<MacroUndoCommand>(
                  QStringLiteral("Key Selected Channel Property"));
              std::vector<PropertyKeyframeRollback> rollbacks;
              bool hasChanges = false;
              for (const auto &target : targetLayers) {
                if (!target) continue;
                const auto property =
                    target->getProperty(selectedRow->propertyName());
                if (!property) continue;
                const auto beforeKeyframes = property->getKeyFrames();
                const bool beforeAnimatable = property->isAnimatable();
                property->setAnimatable(true);
                property->addKeyFrame(currentLayerTime(), property->getValue());
                const bool afterAnimatable = property->isAnimatable();
                const auto afterKeyframes = property->getKeyFrames();
                const bool keyframesChanged = !samePropertyKeyframeSequence(
                    beforeKeyframes, afterKeyframes);
                const bool animatableChanged = beforeAnimatable != afterAnimatable;
                if (keyframesChanged || animatableChanged) {
                  rollbacks.push_back(PropertyKeyframeRollback{
                      target, property, beforeKeyframes, beforeAnimatable});
                  macro->addChild(
                      std::make_unique<SetLayerPropertyKeyframesCommand>(
                          target, selectedRow->propertyName(), beforeKeyframes,
                          afterKeyframes,
                          QStringLiteral("Key Channel Property"),
                          beforeAnimatable, afterAnimatable));
                  hasChanges = true;
                }
                notifyLayerPropertyAnimationChanged(target);
              }
              if (hasChanges) {
                if (auto *mgr = UndoManager::instance();
                    mgr && !mgr->push(std::move(macro))) {
                  for (const auto &rollback : rollbacks) {
                    restorePropertyKeyframesWidget(
                        rollback.property, rollback.keyframes,
                        rollback.animatable);
                    notifyLayerPropertyAnimationChanged(rollback.layer);
                  }
                }
              }
            });
        channelLayout->addWidget(keySelectedButton);
        mainLayout->addWidget(channelBox);
      } else {
        delete channelBox;
      }
    }
  }

  const auto effects = layer->getEffects();
  const bool hasFocusedEffect = !focusedEffectId.trimmed().isEmpty();
  // The dedicated Components tab owns component configuration. Its embedded
  // editor intentionally bypasses the normal layer-property whitelist.
  const auto presentationProfile =
      embeddedComponentEditor
          ? PropertyPresentationProfile{QStringLiteral("components"), {}}
          : propertyPresentationProfile(layer);

  auto orderedLayerGroups = layerGroups;
  if (!presentationProfile.visibleGroups.isEmpty()) {
    const auto groupOrder = [&presentationProfile](const QString &groupName) {
      for (int index = 0;
           index < presentationProfile.visibleGroups.size(); ++index) {
        if (presentationProfile.visibleGroups.at(index).compare(
                groupName.trimmed(), Qt::CaseInsensitive) == 0) {
          return index;
        }
      }
      return std::numeric_limits<int>::max();
    };
    std::stable_sort(
        orderedLayerGroups.begin(), orderedLayerGroups.end(),
        [&groupOrder](const auto &left, const auto &right) {
          return groupOrder(left.name()) < groupOrder(right.name());
        });
  }

  if (!hasFocusedEffect) {
    for (const auto &groupDef : orderedLayerGroups) {
    const QString groupName =
        groupDef.name().isEmpty() ? QStringLiteral("Layer") : groupDef.name();
    if (shouldHideInspectorPropertyGroup(groupName)) {
      continue;
    }
    const bool textAnimatorGroup =
        presentationProfile.id == QStringLiteral("text") &&
        isTextAnimatorPropertyGroup(groupDef);
    if (!presentationAllowsGroup(presentationProfile, groupName) &&
        !textAnimatorGroup) {
      continue;
    }
    const bool isSourceReframe =
        !textAnimatorGroup && isSourceReframeSection(groupName);
    const bool isClonerGroup =
        !textAnimatorGroup && isClonerSection(groupName);
    auto sortedProps =
        applyFavoriteFilter(filteredGroupProperties(
            layer, groupName, inspectorProperties(groupDef.sortedProperties())),
            favoriteOnly);
    applyPresentationPropertyRules(presentationProfile, groupName, sortedProps);
    if (sortedProps.empty()) {
      continue;
    }

    const bool usesCollapsibleHeader = isExpandedInspectorSection(groupName);
    QString displayGroupName = groupName;
    if (groupName == QStringLiteral("Celestial Orbit")) {
      displayGroupName = TranslationManager::instance().tr(
          QStringLiteral("celestial_orbit.title"), groupName);
    } else if (groupName == QStringLiteral("Depth Displacement")) {
      displayGroupName = TranslationManager::instance().tr(
          QStringLiteral("depth_displacement.group"), groupName);
    }
    QGroupBox *group = new QGroupBox(
        usesCollapsibleHeader
            ? QString()
            : (isSourceReframe ? QStringLiteral("Crop / Pan") : displayGroupName));
    auto *groupLayout = new QVBoxLayout(group);
    groupLayout->setContentsMargins(8, 6, 8, 6);
    groupLayout->setSpacing(3);
    applyPropertySectionBox(group);
    applyThemeTextPalette(group, 120);

    if (!textAnimatorGroup &&
        groupName.compare(QStringLiteral("Components"),
                          Qt::CaseInsensitive) == 0) {
      const auto validationIssues = layer->validateLayerComponents();
      if (!validationIssues.empty()) {
        QStringList issueLines;
        issueLines.reserve(static_cast<int>(std::min<std::size_t>(
            validationIssues.size(), static_cast<std::size_t>(4))));
        for (const auto &issue : validationIssues) {
          if (issueLines.size() >= 4) {
            break;
          }
          const QString componentLabel = issue.componentId.trimmed().isEmpty()
              ? QStringLiteral("(unnamed component)")
              : issue.componentId;
          issueLines.push_back(QStringLiteral("%1: %2")
                                   .arg(componentLabel, issue.message));
        }
        auto *validationNote = new QLabel(group);
        validationNote->setObjectName(QStringLiteral("propertySectionNote"));
        validationNote->setWordWrap(true);
        validationNote->setText(
            QStringLiteral("Validation issues: %1")
                .arg(static_cast<int>(validationIssues.size())));
        if (!issueLines.isEmpty()) {
          validationNote->setToolTip(issueLines.join(QStringLiteral("\n")));
          validationNote->setText(validationNote->text() + QStringLiteral("\n") +
                                  issueLines.join(QStringLiteral("\n")));
        }
        applyPropertySectionLabel(validationNote, false);
        applyThemeTextPalette(validationNote, 110);
        groupLayout->addWidget(validationNote);
      }
    }
    QWidget *sectionBody = group;
    CollapsibleSectionButton *collapseButton = nullptr;
    if (usesCollapsibleHeader) {
      collapseButton = new CollapsibleSectionButton(group);
      collapseButton->setText(displayGroupName);
      collapseButton->setChecked(false);
      sectionBody = new QWidget(group);
      auto *sectionBodyLayout = new QVBoxLayout(sectionBody);
      sectionBodyLayout->setContentsMargins(0, 0, 0, 0);
      sectionBodyLayout->setSpacing(5);
      groupLayout->addWidget(collapseButton);
      groupLayout->addWidget(sectionBody);
      collapseButton->setTarget(sectionBody);
    }
    QVBoxLayout *contentLayout = groupLayout;
    if (sectionBody != group) {
      contentLayout = static_cast<QVBoxLayout *>(sectionBody->layout());
    }
    bool addedGroupProperties = false;
    std::vector<ArtifactPropertyEditorRowWidget *> groupRows;
    auto groupPreviewOpacity = ArtifactCore::makeShared<QHash<QString, float>>();
    auto layerPropertyEditSnapshots =
        ArtifactCore::makeShared<QHash<QString, QHash<QString, QVariant>>>();
    auto layerPropertyKeyframeSnapshots =
        ArtifactCore::makeShared<
            QHash<QString, QHash<QString, std::vector<ArtifactCore::KeyFrame>>>>();
    auto layerPropertyAnimatableSnapshots =
        ArtifactCore::makeShared<QHash<QString, QHash<QString, bool>>>();
    auto beginLayerValueEdit =
        [this, layerPropertyEditSnapshots, layerPropertyKeyframeSnapshots,
         layerPropertyAnimatableSnapshots](
            const QString &name, const AbstractPropertyPtr &,
            const QVariant &) {
          auto snapshotIt = layerPropertyEditSnapshots->constFind(name);
          if (snapshotIt != layerPropertyEditSnapshots->cend() &&
              !snapshotIt->isEmpty()) {
            return;
          }
          QHash<QString, QVariant> snapshot;
          QHash<QString, std::vector<ArtifactCore::KeyFrame>> keyframeSnapshot;
          QHash<QString, bool> animatableSnapshot;
          for (const auto &target : this->targetLayers) {
            if (!target) {
              continue;
            }
            const auto property = target->getProperty(name);
            if (property) {
              snapshot.insert(target->id().toQString(), property->getValue());
              keyframeSnapshot.insert(target->id().toQString(),
                                      property->getKeyFrames());
              animatableSnapshot.insert(target->id().toQString(),
                                        property->isAnimatable());
            }
          }
          if (!snapshot.isEmpty()) {
            layerPropertyEditSnapshots->insert(name, std::move(snapshot));
            layerPropertyKeyframeSnapshots->insert(name,
                                                   std::move(keyframeSnapshot));
            layerPropertyAnimatableSnapshots->insert(name,
                                                     std::move(animatableSnapshot));
          }
        };
    auto cancelLayerValueEdit =
        [this, layerPropertyEditSnapshots, layerPropertyKeyframeSnapshots,
         layerPropertyAnimatableSnapshots, groupPreviewOpacity](const QString &name) {
      if (name.compare(QStringLiteral("layer.opacity"),
                       Qt::CaseInsensitive) == 0) {
        for (const auto &target : targetLayers) {
          if (!target) continue;
          const QString id = target->id().toQString();
          if (!groupPreviewOpacity->contains(id)) continue;
          target->setOpacity(groupPreviewOpacity->value(id));
          notifyLayerPropertyPreviewChanged(target);
        }
        groupPreviewOpacity->clear();
      }
      const auto valueSnapshot = layerPropertyEditSnapshots->constFind(name);
      const auto keyframeSnapshot =
          layerPropertyKeyframeSnapshots->constFind(name);
      const auto animatableSnapshot =
          layerPropertyAnimatableSnapshots->constFind(name);
      for (const auto &target : targetLayers) {
        if (!target) continue;
        const QString id = target->id().toQString();
        const auto property = target->getProperty(name);
        if (!property || valueSnapshot == layerPropertyEditSnapshots->cend() ||
            keyframeSnapshot == layerPropertyKeyframeSnapshots->cend() ||
            animatableSnapshot == layerPropertyAnimatableSnapshots->cend() ||
            !valueSnapshot->contains(id) || !keyframeSnapshot->contains(id) ||
            !animatableSnapshot->contains(id)) continue;
        restoreLayerPropertySnapshot(
            target, name, property, valueSnapshot->value(id),
            keyframeSnapshot->value(id), animatableSnapshot->value(id));
      }
      layerPropertyEditSnapshots->remove(name);
      layerPropertyKeyframeSnapshots->remove(name);
      layerPropertyAnimatableSnapshots->remove(name);
    };
    auto commitLayerValue = [this, layer, groupPreviewOpacity,
                             layerPropertyEditSnapshots,
                             layerPropertyKeyframeSnapshots,
                             layerPropertyAnimatableSnapshots](
                                 const QString &name, const QVariant &value) {
      if (!layer) { return; }
      ScopedPropertyEditGuard guard(localPropertyEditDepth);
      if (name.compare(QStringLiteral("layer.opacity"),
                       Qt::CaseInsensitive) == 0) {
        const float newOpacity = std::clamp(value.toFloat(), 0.0f, 1.0f);
        for (const auto &tl : this->targetLayers) {
          if (!tl) { continue; }
          const float oldOpacity = groupPreviewOpacity->value(tl->id().toQString(),
                                                              tl->opacity());
          if (std::abs(oldOpacity - newOpacity) > 0.0001f) {
            auto command = std::make_unique<ChangeLayerOpacityCommand>(
                tl, oldOpacity, newOpacity);
            bool recorded = false;
            if (auto *mgr = UndoManager::instance()) {
              recorded = mgr->push(std::move(command));
            } else {
              command->redo();
              recorded = command->lastOperationSucceeded();
            }
            if (!recorded) {
              tl->setOpacity(oldOpacity);
              notifyLayerPropertyAnimationChanged(tl);
            }
          }
        }
        groupPreviewOpacity->clear();
        layerPropertyEditSnapshots->remove(name);
        layerPropertyKeyframeSnapshots->remove(name);
        layerPropertyAnimatableSnapshots->remove(name);
      } else if (name.compare(QStringLiteral("source.localized"),
                              Qt::CaseInsensitive) == 0) {
        if (auto* service = ArtifactProjectService::instance()) {
          for (const auto& tl : this->targetLayers) {
            if (!tl) continue;
            if (value.toBool()) {
              service->localizeLayerSourceInCurrentComposition(tl->id());
            } else {
              service->relinkSharedLayerSourceInCurrentComposition(tl->id());
            }
          }
        }
        layerPropertyEditSnapshots->remove(name);
        layerPropertyKeyframeSnapshots->remove(name);
        layerPropertyAnimatableSnapshots->remove(name);
        scheduleRebuild(0);
      } else {
        std::unique_ptr<MacroUndoCommand> macro;
        std::vector<PropertyEditRollback> rollbacks;
        bool hasChanges = false;
        const auto snapshotIt = layerPropertyEditSnapshots->constFind(name);
        const auto keyframeSnapshotIt =
            layerPropertyKeyframeSnapshots->constFind(name);
        const auto animatableSnapshotIt =
            layerPropertyAnimatableSnapshots->constFind(name);
        if (snapshotIt != layerPropertyEditSnapshots->cend() ||
            keyframeSnapshotIt != layerPropertyKeyframeSnapshots->cend()) {
          macro = std::make_unique<MacroUndoCommand>(
              QStringLiteral("Edit Layer Property"));
        }
        for (const auto &tl : this->targetLayers) {
          if (!tl) { continue; }
          const auto property = tl->getProperty(name);
          if (!property) { continue; }
          QVariant before = property->getValue();
          if (snapshotIt != layerPropertyEditSnapshots->cend()) {
            const auto beforeIt = snapshotIt->constFind(tl->id().toQString());
            if (beforeIt != snapshotIt->cend()) {
              before = beforeIt.value();
            }
          }
          std::vector<ArtifactCore::KeyFrame> beforeKeyframes;
          if (keyframeSnapshotIt != layerPropertyKeyframeSnapshots->cend()) {
            const auto beforeKeyframeIt =
                keyframeSnapshotIt->constFind(tl->id().toQString());
            if (beforeKeyframeIt != keyframeSnapshotIt->cend()) {
              beforeKeyframes = beforeKeyframeIt.value();
            }
          }
          bool beforeAnimatable = property->isAnimatable();
          if (animatableSnapshotIt != layerPropertyAnimatableSnapshots->cend()) {
            const auto beforeAnimatableIt =
                animatableSnapshotIt->constFind(tl->id().toQString());
            if (beforeAnimatableIt != animatableSnapshotIt->cend()) {
              beforeAnimatable = beforeAnimatableIt.value();
            }
          }
          tl->setLayerPropertyValue(name, value);
          const QVariant afterValue = property->getValue();
          const bool afterAnimatable = property->isAnimatable();
          const auto afterKeyframes = property->getKeyFrames();
          const bool keyframesChanged = !samePropertyKeyframeSequence(
              beforeKeyframes, afterKeyframes);
          const bool animatableChanged = beforeAnimatable != afterAnimatable;
          if (macro && (keyframesChanged || animatableChanged ||
                        before != afterValue)) {
            rollbacks.push_back(PropertyEditRollback{
                tl, name, property, before, beforeKeyframes, beforeAnimatable});
          }
          if (macro && (keyframesChanged || animatableChanged)) {
            macro->addChild(std::make_unique<SetLayerPropertyKeyframesCommand>(
                tl, name, beforeKeyframes, afterKeyframes,
                QStringLiteral("Edit Layer Property Keyframes"),
                beforeAnimatable, afterAnimatable));
            hasChanges = true;
          }
          if (before != afterValue && macro) {
            macro->addChild(std::make_unique<SetLayerPropertyValueCommand>(
                tl, name, before, afterValue));
            hasChanges = true;
          }
        }
        layerPropertyEditSnapshots->remove(name);
        layerPropertyKeyframeSnapshots->remove(name);
        layerPropertyAnimatableSnapshots->remove(name);
        if (hasChanges) {
          if (auto *mgr = UndoManager::instance();
              mgr && !mgr->push(std::move(macro))) {
            for (const auto &rollback : rollbacks) {
              restoreLayerPropertySnapshot(
                  rollback.layer, rollback.propertyName, rollback.property,
                  rollback.value, rollback.keyframes, rollback.animatable);
            }
          }
        }
        if (name.startsWith(QStringLiteral("component.cloner."), Qt::CaseInsensitive) ||
            name.compare(QStringLiteral("component.layout.enabled"), Qt::CaseInsensitive) == 0 ||
            name.compare(QStringLiteral("solid.fillType"), Qt::CaseInsensitive) == 0 ||
            name == QStringLiteral("reveal.enabled") ||
            name == QStringLiteral("reveal.pattern") ||
            name == QStringLiteral("reveal.timingPath") ||
            name == QStringLiteral("reveal.supportPath")) {
          scheduleRebuild(0);
        }
      }
    };
    const auto applyPropertySnapshotMutation =
        [this](const ArtifactAbstractLayerPtr &target,
               const QString &label, const QStringList &propertyNames,
               const std::function<void()> &mutation) {
          if (!target || propertyNames.isEmpty() || !mutation) {
            return false;
          }
          struct PropertySnapshot {
            QString name;
            AbstractPropertyPtr property;
            QVariant before;
            QVariant after;
          };
          std::vector<PropertySnapshot> snapshots;
          for (const auto &name : propertyNames) {
            const auto property = target->getProperty(name);
            if (property) {
              snapshots.push_back(
                  PropertySnapshot{name, property, property->getValue(), {}});
            }
          }
          if (snapshots.empty()) {
            return false;
          }
          mutation();
          auto macro = std::make_unique<MacroUndoCommand>(label);
          std::vector<PropertySnapshot *> changed;
          for (auto &snapshot : snapshots) {
            snapshot.after = snapshot.property->getValue();
            if (snapshot.before != snapshot.after) {
              macro->addChild(std::make_unique<SetLayerPropertyValueCommand>(
                  target, snapshot.name, snapshot.before, snapshot.after));
              changed.push_back(&snapshot);
            }
          }
          if (changed.empty()) {
            return true;
          }
          if (auto *manager = UndoManager::instance()) {
            if (manager->push(std::move(macro))) {
              return true;
            }
            for (const auto *snapshot : changed) {
              target->setLayerPropertyValue(snapshot->name, snapshot->before);
            }
            notifyLayerPropertyAnimationChanged(target);
            return false;
          }
          notifyLayerPropertyAnimationChanged(target);
          return true;
        };
    const auto applyClonerTransformMutation =
        [](const ArtifactAbstractLayerPtr &target, const QString &label,
           const std::function<void()> &mutation) {
          if (!target || !mutation) {
            return false;
          }
          const auto before = target->clonerTransformsSnapshot();
          mutation();
          const auto after = target->clonerTransformsSnapshot();
          if (before == after) {
            return true;
          }
          auto command = std::make_unique<ClonerTransformStackSnapshotCommand>(
              target, before, after);
          if (auto *manager = UndoManager::instance()) {
            if (manager->push(std::move(command))) {
              return true;
            }
            target->restoreClonerTransformsSnapshot(before);
            return false;
          }
          return true;
        };
    auto previewLayerValue = [this, layer, groupPreviewOpacity](
                                  const QString &name, const QVariant &value) {
      if (!layer) { return; }
      // Map generation / decode is a commit-boundary operation. Numeric
      // dragging must not rebuild large maps in continuous input callbacks.
      if (name == QStringLiteral("reveal.enabled") ||
          name == QStringLiteral("reveal.pattern") ||
          name == QStringLiteral("reveal.brushRadius") ||
          name == QStringLiteral("reveal.brushPreset") ||
          name == QStringLiteral("reveal.timingPath") ||
          name == QStringLiteral("reveal.supportPath")) return;

      // MPM Sand property edits rebuild the solver and intentionally reseed
      // its particles. Keep these edits at commit boundaries so slider/text
      // previews cannot repeatedly destroy the running material state.
      if (name.startsWith(QStringLiteral("mpmSand."), Qt::CaseSensitive) &&
          ArtifactCore::dynamicPointerCast<ArtifactMpmSand2DLayer>(layer)) {
        return;
      }

      ScopedPropertyEditGuard guard(localPropertyEditDepth);
      if (name.compare(QStringLiteral("layer.opacity"),
                       Qt::CaseInsensitive) == 0) {
        const float newOpacity = std::clamp(value.toFloat(), 0.0f, 1.0f);
        for (const auto &tl : this->targetLayers) {
          if (!tl) { continue; }
          const QString id = tl->id().toQString();
          if (!groupPreviewOpacity->contains(id)) {
            groupPreviewOpacity->insert(id, tl->opacity());
          }
          tl->setOpacity(newOpacity);
          notifyLayerPropertyPreviewChanged(tl);
        }
      } else if (name.compare(QStringLiteral("source.localized"),
                              Qt::CaseInsensitive) == 0) {
        // Identity changes are commit-only because they create an Undo command.
        return;
      } else {
        for (const auto &tl : targetLayers) {
          if (!tl) { continue; }
          tl->setLayerPropertyValue(name, value);
          notifyLayerPropertyPreviewChanged(tl);
        }
        if (name.startsWith(QStringLiteral("component.cloner."), Qt::CaseInsensitive) ||
            name.compare(QStringLiteral("component.layout.enabled"), Qt::CaseInsensitive) == 0 ||
            name.compare(QStringLiteral("solid.fillType"), Qt::CaseInsensitive) == 0) {
          scheduleRebuild(0);
        }
      }
    };

    if (isClonerGroup) {
      auto *headerRow = new QWidget(group);
      auto *headerLayout = new QHBoxLayout(headerRow);
      headerLayout->setContentsMargins(0, 0, 0, 0);
      headerLayout->setSpacing(8);
      auto *note = new QLabel(
          QStringLiteral("Stack any number of clone transforms and reorder them in evaluation order."),
          group);
      note->setObjectName(QStringLiteral("propertySectionNote"));
      note->setWordWrap(true);
      applyPropertySectionLabel(note, false);
      applyThemeTextPalette(note, 120);
      headerLayout->addWidget(note, 1);
      auto *addTransformButton = new QPushButton(QStringLiteral("Add Transform"), group);
      addTransformButton->setCursor(Qt::PointingHandCursor);
      headerLayout->addWidget(addTransformButton, 0);
      contentLayout->addWidget(headerRow);
      addedGroupProperties = true;
      QObject::connect(addTransformButton, &QPushButton::clicked, group,
                       [this, layer, applyClonerTransformMutation]() {
        if (!layer) {
          return;
        }
        ScopedPropertyEditGuard guard(localPropertyEditDepth);
        applyClonerTransformMutation(
            layer, QStringLiteral("Add Cloner Transform"), [layer]() {
              layer->setLayerPropertyValue(
                  QStringLiteral("component.cloner.transforms.add"), true);
            });
        notifyLayerPropertyAnimationChanged(layer);
        pendingScrollGroupName = QStringLiteral("Cloner");
        scheduleRebuild(0);
      });

      std::vector<AbstractPropertyPtr> baseProps;
      std::map<int, std::vector<AbstractPropertyPtr>> transformProps;
      for (const auto &prop : sortedProps) {
        if (!prop) {
          continue;
        }
        const QString name = prop->getName();
        const QString prefix = QStringLiteral("component.cloner.transforms.");
        if (!name.startsWith(prefix, Qt::CaseInsensitive)) {
          baseProps.push_back(prop);
          continue;
        }
        const QString tail = name.mid(prefix.size());
        const QStringList parts = tail.split(QLatin1Char('.'), Qt::SkipEmptyParts);
        if (parts.size() != 2) {
          baseProps.push_back(prop);
          continue;
        }
        bool ok = false;
        const int index = parts[0].toInt(&ok);
        if (!ok || index < 0) {
          baseProps.push_back(prop);
          continue;
        }
        transformProps[index].push_back(prop);
      }

      if (!baseProps.empty()) {
        addRowsFromProperties(
            group, contentLayout, baseProps, filterText, commitLayerValue,
            previewLayerValue, currentLayerTime, notifyLayerKeyframeChanged,
            layer, &addedGroupProperties, groupName, &propertyEditors, &groupRows,
            decorateLayerRow, updateLayerRowValue, beginLayerValueEdit,
            cancelLayerValueEdit, targetLayerMutationIds);
      }

      for (auto &[transformIndex, props] : transformProps) {
        if (props.empty()) {
          continue;
        }
        auto findProp = [&](const QString &suffix) {
          const QString target = QStringLiteral("component.cloner.transforms.%1.%2")
                                     .arg(transformIndex)
                                     .arg(suffix);
          auto it = std::find_if(props.begin(), props.end(),
                                 [&target](const auto &candidate) {
                                   return candidate &&
                                       candidate->getName().compare(target, Qt::CaseInsensitive) == 0;
                                 });
          return it != props.end() ? *it : AbstractPropertyPtr{};
        };
        const auto nameProp = findProp(QStringLiteral("name"));
        const QString transformTitle =
            nameProp && !nameProp->getValue().toString().trimmed().isEmpty()
                ? nameProp->getValue().toString().trimmed()
                : QStringLiteral("Transform %1").arg(transformIndex + 1);

        auto *transformBox = new QGroupBox(group);
        auto *transformLayout = new QVBoxLayout(transformBox);
        transformLayout->setContentsMargins(8, 6, 8, 6);
        transformLayout->setSpacing(5);
        applyPropertySectionBox(transformBox);
        applyThemeTextPalette(transformBox, 118);

        auto *collapseButton = new CollapsibleSectionButton(transformBox);
        collapseButton->setText(transformTitle);
        collapseButton->setChecked(true);
        transformLayout->addWidget(collapseButton);

        auto *actionRow = new QWidget(transformBox);
        auto *actionLayout = new QHBoxLayout(actionRow);
        actionLayout->setContentsMargins(20, 0, 0, 0);
        actionLayout->setSpacing(6);
        auto *moveUpButton = new QPushButton(QStringLiteral("Up"), actionRow);
        auto *moveDownButton = new QPushButton(QStringLiteral("Down"), actionRow);
        auto *duplicateButton = new QPushButton(QStringLiteral("Duplicate"), actionRow);
        auto *removeButton = new QPushButton(QStringLiteral("Remove"), actionRow);
        moveUpButton->setEnabled(transformIndex > 0);
        moveDownButton->setEnabled(transformIndex + 1 < static_cast<int>(transformProps.size()));
        for (auto *button : {moveUpButton, moveDownButton, duplicateButton, removeButton}) {
          button->setCursor(Qt::PointingHandCursor);
          actionLayout->addWidget(button);
        }
        actionLayout->addStretch();
        transformLayout->addWidget(actionRow);

        auto *sectionBody = new QWidget(transformBox);
        auto *sectionBodyLayout = new QVBoxLayout(sectionBody);
        sectionBodyLayout->setContentsMargins(0, 0, 0, 0);
        sectionBodyLayout->setSpacing(5);
        collapseButton->setTarget(sectionBody);
        transformLayout->addWidget(sectionBody);

        QObject::connect(moveUpButton, &QPushButton::clicked, transformBox,
                         [this, layer, transformIndex,
                          applyClonerTransformMutation]() {
                           if (!layer) { return; }
                           ScopedPropertyEditGuard guard(localPropertyEditDepth);
                           applyClonerTransformMutation(
                               layer, QStringLiteral("Move Cloner Transform Up"),
                               [layer, transformIndex]() {
                                 layer->setLayerPropertyValue(
                                     QStringLiteral("component.cloner.transforms.moveUp"),
                                     transformIndex);
                               });
                           notifyLayerPropertyAnimationChanged(layer);
                           pendingScrollGroupName = QStringLiteral("Cloner");
                           scheduleRebuild(0);
                         });
        QObject::connect(moveDownButton, &QPushButton::clicked, transformBox,
                         [this, layer, transformIndex,
                          applyClonerTransformMutation]() {
                           if (!layer) { return; }
                           ScopedPropertyEditGuard guard(localPropertyEditDepth);
                           applyClonerTransformMutation(
                               layer, QStringLiteral("Move Cloner Transform Down"),
                               [layer, transformIndex]() {
                                 layer->setLayerPropertyValue(
                                     QStringLiteral("component.cloner.transforms.moveDown"),
                                     transformIndex);
                               });
                           notifyLayerPropertyAnimationChanged(layer);
                           pendingScrollGroupName = QStringLiteral("Cloner");
                           scheduleRebuild(0);
                         });
        QObject::connect(duplicateButton, &QPushButton::clicked, transformBox,
                         [this, layer, transformIndex,
                          applyClonerTransformMutation]() {
                           if (!layer) { return; }
                           ScopedPropertyEditGuard guard(localPropertyEditDepth);
                           applyClonerTransformMutation(
                               layer, QStringLiteral("Duplicate Cloner Transform"),
                               [layer, transformIndex]() {
                                 layer->setLayerPropertyValue(
                                     QStringLiteral("component.cloner.transforms.duplicate"),
                                     transformIndex);
                               });
                           notifyLayerPropertyAnimationChanged(layer);
                           pendingScrollGroupName = QStringLiteral("Cloner");
                           scheduleRebuild(0);
                         });
        QObject::connect(removeButton, &QPushButton::clicked, transformBox,
                         [this, layer, transformIndex,
                          applyClonerTransformMutation]() {
                           if (!layer) { return; }
                           ScopedPropertyEditGuard guard(localPropertyEditDepth);
                           applyClonerTransformMutation(
                               layer, QStringLiteral("Remove Cloner Transform"),
                               [layer, transformIndex]() {
                                 layer->setLayerPropertyValue(
                                     QStringLiteral("component.cloner.transforms.remove"),
                                     transformIndex);
                               });
                           notifyLayerPropertyAnimationChanged(layer);
                           pendingScrollGroupName = QStringLiteral("Cloner");
                           scheduleRebuild(0);
                         });

        std::vector<ArtifactPropertyEditorRowWidget *> transformRows;
        addRowsFromProperties(
            transformBox, sectionBodyLayout, props, filterText, commitLayerValue,
            previewLayerValue, currentLayerTime, notifyLayerKeyframeChanged,
            layer, &addedGroupProperties, transformTitle, &propertyEditors, &transformRows,
            decorateLayerRow, updateLayerRowValue, beginLayerValueEdit,
            cancelLayerValueEdit, targetLayerMutationIds);
        if (!transformRows.empty()) {
          alignPropertyRowLabels(transformRows, kPropertyRowLabelMinWidth,
                                 kPropertyRowLabelMaxWidth);
        }
        contentLayout->addWidget(transformBox);
      }
    } else if (isSourceReframe) {
      bool sourceCropEnabled = false;
      for (const auto &prop : sortedProps) {
        if (prop &&
            prop->getName().compare(QStringLiteral("sourceCrop.enabled"),
                                    Qt::CaseInsensitive) == 0) {
          sourceCropEnabled = prop->getValue().toBool();
          break;
        }
      }

      if (!sourceCropEnabled) {
        auto *enableButton = new QPushButton(QStringLiteral("Show Crop / Pan"),
                                             group);
        enableButton->setCursor(Qt::PointingHandCursor);
        contentLayout->addWidget(enableButton);
      QObject::connect(enableButton, &QPushButton::clicked, group,
                         [this, layer, applyPropertySnapshotMutation]() {
                           if (!layer) {
                             return;
                           }
                           ScopedPropertyEditGuard guard(localPropertyEditDepth);
                           const auto sourceSize = layer->sourceSize();
                           const auto cropWidth = layer->getProperty(
                               QStringLiteral("sourceCrop.cropWidth"));
                           const auto cropHeight = layer->getProperty(
                               QStringLiteral("sourceCrop.cropHeight"));
                           const bool needsInitialCrop =
                               sourceSize.width > 0 && sourceSize.height > 0 &&
                               (!cropWidth || !cropHeight ||
                                cropWidth->getValue().toDouble() <= 0.0 ||
                                cropHeight->getValue().toDouble() <= 0.0);
                           QStringList propertyNames{
                               QStringLiteral("sourceCrop.enabled")};
                           if (needsInitialCrop) {
                             propertyNames << QStringLiteral("sourceCrop.cropX")
                                           << QStringLiteral("sourceCrop.cropY")
                                           << QStringLiteral("sourceCrop.cropWidth")
                                           << QStringLiteral("sourceCrop.cropHeight");
                           }
                           applyPropertySnapshotMutation(
                               layer, QStringLiteral("Enable Crop / Pan"),
                               propertyNames, [layer, sourceSize,
                                               needsInitialCrop]() {
                                 if (!layer->setLayerPropertyValue(
                                         QStringLiteral("sourceCrop.enabled"),
                                         true)) {
                                   return;
                                 }
                                 if (needsInitialCrop) {
                                   layer->setLayerPropertyValue(
                                       QStringLiteral("sourceCrop.cropX"), 0.0);
                                   layer->setLayerPropertyValue(
                                       QStringLiteral("sourceCrop.cropY"), 0.0);
                                   layer->setLayerPropertyValue(
                                       QStringLiteral("sourceCrop.cropWidth"),
                                       sourceSize.width);
                                   layer->setLayerPropertyValue(
                                       QStringLiteral("sourceCrop.cropHeight"),
                                       sourceSize.height);
                                 }
                               });
                           rebuildSignature.clear();
                           invalidatePropertyValueCache();
                           pendingScrollGroupName = QStringLiteral("Crop / Pan");
                           scheduleRebuild(0);
                         });

        auto *note = new QLabel(
            QStringLiteral("Enable Crop / Pan to reveal source window and motion controls."),
            group);
        note->setObjectName(QStringLiteral("propertySectionNote"));
        note->setWordWrap(true);
        applyPropertySectionLabel(note, false);
        applyThemeTextPalette(note, 120);
        contentLayout->addWidget(note);

        addedGroupProperties = true;
      } else {
      auto *headerRow = new QWidget(group);
      auto *headerLayout = new QHBoxLayout(headerRow);
      headerLayout->setContentsMargins(0, 0, 0, 0);
      headerLayout->setSpacing(8);
      auto *note = new QLabel(
          QStringLiteral("Crop / Pan views the source, and Layer Transform places it in comp."));
      note->setObjectName(QStringLiteral("propertySectionNote"));
      note->setWordWrap(true);
      applyPropertySectionLabel(note, false);
      applyThemeTextPalette(note, 120);
      headerLayout->addWidget(note, 1);

      auto *resetButton = new QPushButton(QStringLiteral("Reset Crop / Pan"), group);
      resetButton->setCursor(Qt::PointingHandCursor);
      resetButton->setToolTip(QStringLiteral("Restore crop, pan, zoom, rotation, and anchor to defaults."));
      headerLayout->addWidget(resetButton, 0);

      auto *disableButton = new QPushButton(QStringLiteral("Disable Crop / Pan"), group);
      disableButton->setCursor(Qt::PointingHandCursor);
      disableButton->setToolTip(QStringLiteral("Turn off Crop / Pan without changing the current values."));
      headerLayout->addWidget(disableButton, 0);

      contentLayout->addWidget(headerRow);

      QObject::connect(resetButton, &QPushButton::clicked, group,
                       [this, layer, applyPropertySnapshotMutation]() {
        if (!layer) {
          return;
        }
        ScopedPropertyEditGuard guard(localPropertyEditDepth);
        const auto sourceSize = layer->sourceSize();
        const bool hasSourceSize = sourceSize.width > 0 && sourceSize.height > 0;
        const QStringList propertyNames{
            QStringLiteral("sourceCrop.enabled"),
            QStringLiteral("sourceCrop.panX"),
            QStringLiteral("sourceCrop.panY"),
            QStringLiteral("sourceCrop.zoom"),
            QStringLiteral("sourceCrop.rotation"),
            QStringLiteral("sourceCrop.anchorX"),
            QStringLiteral("sourceCrop.anchorY"),
            QStringLiteral("sourceCrop.preserveAspect"),
            QStringLiteral("sourceCrop.cropX"),
            QStringLiteral("sourceCrop.cropY"),
            QStringLiteral("sourceCrop.cropWidth"),
            QStringLiteral("sourceCrop.cropHeight")};
        applyPropertySnapshotMutation(
            layer, QStringLiteral("Reset Crop / Pan"), propertyNames,
            [layer, sourceSize, hasSourceSize]() {
              layer->setLayerPropertyValue(QStringLiteral("sourceCrop.enabled"), true);
              layer->setLayerPropertyValue(QStringLiteral("sourceCrop.panX"), 0.0);
              layer->setLayerPropertyValue(QStringLiteral("sourceCrop.panY"), 0.0);
              layer->setLayerPropertyValue(QStringLiteral("sourceCrop.zoom"), 1.0);
              layer->setLayerPropertyValue(QStringLiteral("sourceCrop.rotation"), 0.0);
              layer->setLayerPropertyValue(QStringLiteral("sourceCrop.anchorX"), 0.5);
              layer->setLayerPropertyValue(QStringLiteral("sourceCrop.anchorY"), 0.5);
              layer->setLayerPropertyValue(QStringLiteral("sourceCrop.preserveAspect"), true);
              if (hasSourceSize) {
                layer->setLayerPropertyValue(QStringLiteral("sourceCrop.cropX"), 0.0);
                layer->setLayerPropertyValue(QStringLiteral("sourceCrop.cropY"), 0.0);
                layer->setLayerPropertyValue(QStringLiteral("sourceCrop.cropWidth"), sourceSize.width);
                layer->setLayerPropertyValue(QStringLiteral("sourceCrop.cropHeight"), sourceSize.height);
              }
            });
        invalidatePropertyValueCache();
      });

      QObject::connect(disableButton, &QPushButton::clicked, group,
                       [this, layer, applyPropertySnapshotMutation]() {
        if (!layer) {
          return;
        }
        ScopedPropertyEditGuard guard(localPropertyEditDepth);
        applyPropertySnapshotMutation(
            layer, QStringLiteral("Disable Crop / Pan"),
            QStringList{QStringLiteral("sourceCrop.enabled")}, [layer]() {
              layer->setLayerPropertyValue(QStringLiteral("sourceCrop.enabled"),
                                            false);
            });
        rebuildSignature.clear();
        invalidatePropertyValueCache();
        scheduleRebuild(0);
      });

      auto collectProps = [](const std::vector<AbstractPropertyPtr> &src,
                             const auto &names) {
        std::vector<AbstractPropertyPtr> out;
        for (const auto &name : names) {
          const QString target = QString::fromUtf8(name);
          auto it = std::find_if(src.begin(), src.end(),
                                 [&target](const AbstractPropertyPtr &prop) {
                                   return prop && prop->getName().compare(target, Qt::CaseInsensitive) == 0;
                                 });
          if (it != src.end()) {
            out.push_back(*it);
          }
        }
        return out;
      };

      const auto windowProps = collectProps(
          sortedProps,
          std::array<const char *, 8>{
              "sourceCrop.enabled", "sourceCrop.cropX", "sourceCrop.cropY",
              "sourceCrop.cropWidth", "sourceCrop.cropHeight",
              "sourceCrop.anchorX", "sourceCrop.anchorY",
              "sourceCrop.preserveAspect"});
      const auto motionProps = collectProps(
          sortedProps,
          std::array<const char *, 4>{
              "sourceCrop.panX", "sourceCrop.panY",
              "sourceCrop.zoom", "sourceCrop.rotation"});

      if (!windowProps.empty()) {
        auto *windowLabel = new QLabel(QStringLiteral("Crop"), group);
        windowLabel->setObjectName(QStringLiteral("propertySectionLabel"));
        applyPropertySectionLabel(windowLabel, true);
        contentLayout->addWidget(windowLabel);

        std::vector<ArtifactPropertyEditorRowWidget *> windowRows;
        addRowsFromProperties(
            group, contentLayout, windowProps, filterText, commitLayerValue,
            previewLayerValue, currentLayerTime, notifyLayerKeyframeChanged,
            layer, &addedGroupProperties, groupName, &propertyEditors, &windowRows,
            decorateLayerRow, updateLayerRowValue, beginLayerValueEdit,
            cancelLayerValueEdit, targetLayerMutationIds);
        groupRows.insert(groupRows.end(), windowRows.begin(), windowRows.end());
      }

      if (!motionProps.empty()) {
        auto *motionLabel = new QLabel(QStringLiteral("Pan"), group);
        motionLabel->setObjectName(QStringLiteral("propertySectionLabel"));
        applyPropertySectionLabel(motionLabel, true);
        contentLayout->addWidget(motionLabel);

        std::vector<ArtifactPropertyEditorRowWidget *> motionRows;
        addRowsFromProperties(
            group, contentLayout, motionProps, filterText, commitLayerValue,
            previewLayerValue, currentLayerTime, notifyLayerKeyframeChanged,
            layer, &addedGroupProperties, groupName, &propertyEditors, &motionRows,
            decorateLayerRow, updateLayerRowValue, beginLayerValueEdit,
            cancelLayerValueEdit, targetLayerMutationIds);
        groupRows.insert(groupRows.end(), motionRows.begin(), motionRows.end());
      }
      }
    } else {
      addRowsFromProperties(
          group, contentLayout, sortedProps, filterText, commitLayerValue,
          previewLayerValue, currentLayerTime, notifyLayerKeyframeChanged,
          layer, &addedGroupProperties, groupName, &propertyEditors, &groupRows,
          decorateLayerRow, updateLayerRowValue, beginLayerValueEdit,
          cancelLayerValueEdit, targetLayerMutationIds);
    }

    const bool hasSourceCrop =
        layer && layer->getProperty(QStringLiteral("sourceCrop.enabled")) &&
        layer->getProperty(QStringLiteral("sourceCrop.cropX")) &&
        layer->getProperty(QStringLiteral("sourceCrop.panX"));
    if (!embeddedComponentEditor &&
        groupName.compare(QStringLiteral("Transform"), Qt::CaseInsensitive) == 0 &&
        hasSourceCrop) {
      auto *buttonRow = new QWidget(group);
      auto *buttonLayout = new QHBoxLayout(buttonRow);
      buttonLayout->setContentsMargins(20, 0, 4, 0);
      buttonLayout->setSpacing(0);
      auto *enableButton = new QPushButton(
          layer->getProperty(QStringLiteral("sourceCrop.enabled")) &&
                  layer->getProperty(QStringLiteral("sourceCrop.enabled"))->getValue().toBool()
              ? QStringLiteral("Edit Crop / Pan")
              : QStringLiteral("Add Crop / Pan"),
          buttonRow);
      enableButton->setCursor(Qt::PointingHandCursor);
      buttonLayout->addWidget(enableButton);
      buttonLayout->addStretch();
      contentLayout->addWidget(buttonRow);
      QObject::connect(enableButton, &QPushButton::clicked, group, [this, layer]() {
        if (!layer) {
          return;
        }
        ScopedPropertyEditGuard guard(localPropertyEditDepth);
        const auto enabledProperty =
            layer->getProperty(QStringLiteral("sourceCrop.enabled"));
        const bool wasEnabled =
            enabledProperty && enabledProperty->getValue().toBool();
        const auto sourceSize = layer->sourceSize();
        const auto cropWidth =
            layer->getProperty(QStringLiteral("sourceCrop.cropWidth"));
        const auto cropHeight =
            layer->getProperty(QStringLiteral("sourceCrop.cropHeight"));
        const bool needsInitialCrop =
            !wasEnabled && sourceSize.width > 0 && sourceSize.height > 0 &&
            (!cropWidth || !cropHeight ||
             cropWidth->getValue().toDouble() <= 0.0 ||
             cropHeight->getValue().toDouble() <= 0.0);
        if (!layer->setLayerPropertyValue(
                QStringLiteral("sourceCrop.enabled"), true)) {
          return;
        }
        if (enabledProperty) {
          enabledProperty->setValue(true);
        }
        if (needsInitialCrop) {
          layer->setLayerPropertyValue(QStringLiteral("sourceCrop.cropX"), 0.0);
          layer->setLayerPropertyValue(QStringLiteral("sourceCrop.cropY"), 0.0);
          layer->setLayerPropertyValue(QStringLiteral("sourceCrop.cropWidth"),
                                       sourceSize.width);
          layer->setLayerPropertyValue(QStringLiteral("sourceCrop.cropHeight"),
                                       sourceSize.height);
        }
        notifyLayerPropertyAnimationChanged(layer);
        pendingScrollGroupName = QStringLiteral("Crop / Pan");
        if (!wasEnabled) {
          rebuildSignature.clear();
        }
        invalidatePropertyValueCache();
        scheduleRebuild(0);
      });
      addedGroupProperties = true;
    }

    if (addedGroupProperties) {
      alignPropertyRowLabels(groupRows, kPropertyRowLabelMinWidth,
                             kPropertyRowLabelMaxWidth);
      mainLayout->addWidget(group);
      hasAnyProperties = true;
    } else {
      delete group;
    }
  }

  }

  for (const auto &effect : effects) {
    if (!effect)
      continue;
    if (hasFocusedEffect && effect->effectID().toQString() != focusedEffectId) {
      continue;
    }

    const auto presentation = describeEffectPresentation(effect);
    QGroupBox *group = new QGroupBox(presentation.headingText);
    auto *groupLayout = new QVBoxLayout(group);
    groupLayout->setContentsMargins(10, 8, 10, 8);
    groupLayout->setSpacing(5);
    applyPropertySectionBox(group);
    applyThemeTextPalette(group, 120);

    auto *effectActions = new QWidget(group);
    auto *effectActionsLayout = new QHBoxLayout(effectActions);
    effectActionsLayout->setContentsMargins(0, 0, 0, 0);
    effectActionsLayout->setSpacing(4);
    auto *enabledButton = new QToolButton(effectActions);
    enabledButton->setCheckable(true);
    enabledButton->setAutoRaise(true);
    enabledButton->setText(QStringLiteral("Enabled"));
    enabledButton->setChecked(effect->isEnabled());
    enabledButton->setToolTip(QStringLiteral("Enable or disable this effect"));
    effectActionsLayout->addWidget(enabledButton);
    auto *removeButton = new QToolButton(effectActions);
    removeButton->setAutoRaise(true);
    removeButton->setText(QStringLiteral("Remove"));
    removeButton->setToolTip(QStringLiteral("Remove this effect (Undo available)"));
    effectActionsLayout->addWidget(removeButton);
    effectActionsLayout->addStretch();
    groupLayout->addWidget(effectActions);
    QObject::connect(enabledButton, &QToolButton::toggled, group,
                     [this, layer, effect](bool enabled) {
                       auto *service = ArtifactEffectService::instance();
                       if (!service || !layer) {
                         return;
                       }
                       const auto result = service->setEffectEnabled(
                           layer->id(), effect->effectID().toQString(), enabled);
                       if (!result.success) {
                         effect->setEnabled(!enabled);
                         return;
                       }
                       scheduleRebuild(0);
                     });
    QObject::connect(removeButton, &QToolButton::clicked, group,
                     [this, layer, effect, group](bool) {
                       if (!layer) {
                         return;
                       }
                       const auto result = QMessageBox::question(
                           group, QStringLiteral("Remove Effect"),
                           QStringLiteral("Remove %1 from this layer?")
                               .arg(effect->displayName().toQString()),
                           QMessageBox::Yes | QMessageBox::No,
                           QMessageBox::No);
                       if (result != QMessageBox::Yes) {
                         return;
                       }
                       auto *service = ArtifactEffectService::instance();
                       if (!service) {
                         return;
                       }
                       if (service->removeEffectFromLayer(
                               layer->id(), effect->effectID().toQString())
                               .success) {
                         focusedEffectId.clear();
                         scheduleRebuild(0);
                       }
                     });

    auto *stageLabel = new QLabel(presentation.stageNoteText, group);
    stageLabel->setObjectName(QStringLiteral("propertySectionNote"));
    stageLabel->setWordWrap(true);
    applyPresentationToneLabel(stageLabel, presentation.badgeTone, false);
    groupLayout->addWidget(stageLabel);

    ArtifactCore::PropertyGroup propGroup(effect->displayName().toQString());
    for (const auto &p : effect->editableProperties()) {
      if (p) {
        propGroup.addProperty(p);
      }
    }

    auto sortedProps = propGroup.sortedProperties();
    // Apply favorites filter for effects too when in favorite-only mode
    if (favoriteOnly) {
      const auto favs = loadFavoriteProperties();
      if (!favs.isEmpty()) {
        std::vector<AbstractPropertyPtr> favFiltered;
        favFiltered.reserve(sortedProps.size());
        for (const auto &p : sortedProps) {
          if (p && favs.contains(p->getName(), Qt::CaseInsensitive)) {
            favFiltered.push_back(p);
          }
        }
        sortedProps.swap(favFiltered);
      } else {
        sortedProps.clear();
      }
    }
    if (sortedProps.empty()) {
      delete group;
      continue;
    }
    bool addedGroupProperties = false;
    std::vector<ArtifactPropertyEditorRowWidget *> effectRows;
    addRowsFromProperties(
        group, groupLayout, sortedProps, filterText,
        [this, layer, effect](const QString &name, const QVariant &value) {
          ScopedPropertyEditGuard guard(localPropertyEditDepth);
          if (name == QStringLiteral("Effect Region Enabled")) {
            if (value.toBool()) effect->setEffectRegion(effect->hasEffectRegion() ? effect->effectRegion() : QRectF(0, 0, 1, 1));
            else effect->clearEffectRegion();
          } else if (name.startsWith(QStringLiteral("Effect Region "))) {
            QRectF region = effect->hasEffectRegion() ? effect->effectRegion() : QRectF(0, 0, 1, 1);
            if (name.endsWith(QStringLiteral(" X"))) region.moveLeft(value.toDouble());
            else if (name.endsWith(QStringLiteral(" Y"))) region.moveTop(value.toDouble());
            else if (name.endsWith(QStringLiteral(" Width"))) region.setWidth(std::max(0.0, value.toDouble()));
            else if (name.endsWith(QStringLiteral(" Height"))) region.setHeight(std::max(0.0, value.toDouble()));
            effect->setEffectRegion(region);
          } else if (!effect->setCommonPropertyValue(name, value)) effect->setPropertyValue(name, value);
          commitEffectPreview(layer);
        },
        [this, layer, effect](const QString &name, const QVariant &value) {
          ScopedPropertyEditGuard guard(localPropertyEditDepth);
          if (name == QStringLiteral("Effect Region Enabled")) {
            if (value.toBool()) effect->setEffectRegion(effect->hasEffectRegion() ? effect->effectRegion() : QRectF(0, 0, 1, 1));
            else effect->clearEffectRegion();
          } else if (name.startsWith(QStringLiteral("Effect Region "))) {
            QRectF region = effect->hasEffectRegion() ? effect->effectRegion() : QRectF(0, 0, 1, 1);
            if (name.endsWith(QStringLiteral(" X"))) region.moveLeft(value.toDouble());
            else if (name.endsWith(QStringLiteral(" Y"))) region.moveTop(value.toDouble());
            else if (name.endsWith(QStringLiteral(" Width"))) region.setWidth(std::max(0.0, value.toDouble()));
            else if (name.endsWith(QStringLiteral(" Height"))) region.setHeight(std::max(0.0, value.toDouble()));
            effect->setEffectRegion(region);
          } else if (!effect->setCommonPropertyValue(name, value)) effect->setPropertyValue(name, value);
          scheduleEffectPreview(layer);
        },
        currentLayerTime,
        notifyLayerKeyframeChanged,
        layer,
        &addedGroupProperties, presentation.headingText, &propertyEditors, &effectRows,
        [this, layer, effect, decorateLayerRow](ArtifactPropertyEditorRowWidget *row,
                              const AbstractPropertyPtr &property) {
          decorateLayerRow(row, property);
          if (!row || !property || !property->isAnimatable()) {
            return;
          }
          const QString propertyName = property->getName();
          row->setAuxAction(
              [this, layer, effect, propertyName]() {
                if (editEffectPropertyModulation(owner, layer, effect,
                                                  propertyName)) {
                  scheduleRebuild(0);
                  scheduleUpdateValues();
                }
              },
              QStringLiteral("Add Modulation…"));
        });

    if (addedGroupProperties) {
        alignPropertyRowLabels(effectRows, kPropertyRowLabelMinWidth,
                               kEffectRowLabelMaxWidth);
      mainLayout->addWidget(group);
      hasAnyProperties = true;
    } else {
      delete group;
    }
  }

  if (!hasAnyProperties) {
    QLabel *emptyProps = new QLabel("No editable properties");
    emptyProps->setAlignment(Qt::AlignCenter);
    applyPropertySectionLabel(emptyProps, true);
    mainLayout->addWidget(emptyProps);
  }

  mainLayout->addStretch();
  applyLockState();

  // 再利用されなかったウィジェットを削除
  if (!pendingScrollGroupName.isEmpty()) {
    QTimer::singleShot(0, owner, [this]() { scrollToGroupByName(pendingScrollGroupName); });
    pendingScrollGroupName.clear();
  }

  finishRebuild();
}

void ArtifactPropertyWidget::Impl::scrollToGroupByName(const QString &groupName) {
  if (groupName.isEmpty() || !owner) {
    return;
  }
  const auto groups = owner->findChildren<QGroupBox *>();
  for (auto *group : groups) {
    if (!group) {
      continue;
    }
    if (group->title().compare(groupName, Qt::CaseInsensitive) == 0) {
      owner->ensureWidgetVisible(group, 16, 16);
      return;
    }
  }
}

} // namespace Artifact
